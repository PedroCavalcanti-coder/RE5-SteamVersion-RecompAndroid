/* vk2_framegen.c - ver vk2_framegen.h. Cadeia de compute: vk2_fg_graph.c. Ritmo: vk2_fg_pace.h. */
#include "vk2_framegen.h"

#include <stdio.h>

#include "re5/display_rate.h"
#include "re5/stats.h"
#include "re5/thread.h"
#include "vk2_fg_graph.h"
#include "vk2_fg_pace.h"

#define QMAX 2                 /* quadros entregues e ainda não mostrados */
#define NFENCE (QMAX + 1)

typedef struct { uint32_t real; int gen; VkFence fence; uint64_t hold; } fg_item;

struct vk2_framegen {
    uint8_t *dll;
    size_t dll_size;
    vk2_fg_graph *g;           /* NULL até o primeiro Present (o tamanho é o do back buffer) */
    uint32_t w, h;
    VkFormat fmt;
    float flow;                /* 0 = automático */
    int perf, relaxed;
    vk2_fg_pace pace;
    uint64_t refresh_ns;
    int depth;                 /* quadros que a swapchain deixa na fila; 0 = não gera */
    VkSemaphore acq2[VK_SLOTS];
    VkFence fence[NFENCE];
    uint32_t fence_at;
    VkDescriptorPool dpool;    /* vk2_framegen_draw */
    VkDescriptorSet dset;
    VkImageView dview;

    re5_mutex mu;              /* a fila abaixo */
    re5_cond cv;
    fg_item q[QMAX];
    uint32_t qhead, qn;        /* qn conta o que está sendo mostrado agora */
    int stale, started;
    re5_mutex swmu;            /* a swapchain: vkAcquireNextImageKHR (jogo) x vkQueuePresentKHR (thread) */

    uint64_t log_at;           /* resumo no log */
    uint32_t n_real, n_gen, n_why[4];
    uint64_t last_real, sum_a, sum_b;   /* com mu: real -> gerado e gerado -> real, na thread de apresentação */
    uint32_t n_ab;
};

int vk2_framegen_requested(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RE5VK2_FRAMEGEN");
        on = e && *e == '1';
    }
    return on;
}

static void load_dll(vk2_framegen *f)
{
    const char *path = getenv("RE5VK2_FRAMEGEN_DLL");
    if (!path || !*path)
        re5_fatal("vk2", "geração de quadros ligada (RE5VK2_FRAMEGEN=1) sem a Lossless.dll: aponte RE5VK2_FRAMEGEN_DLL para o arquivo da sua "
                         "cópia do Lossless Scaling (Steam), ou desligue a geração de quadros");
    FILE *fp = fopen(path, "rb");
    if (!fp) re5_fatal("vk2", "geração de quadros: não abriu a Lossless.dll em '%s' (escolha o arquivo de novo ou desligue a opção)", path);
    long n = -1;
    if (fseek(fp, 0, SEEK_END) == 0) n = ftell(fp);
    rewind(fp);
    if (n < 1024 || n > (64l << 20)) re5_fatal("vk2", "geração de quadros: '%s' tem %ld bytes; não é a Lossless.dll", path, n);
    f->dll = malloc((size_t)n);
    if (!f->dll) re5_fatal("vk2", "sem memória (Lossless.dll)");
    f->dll_size = fread(f->dll, 1, (size_t)n, fp);
    fclose(fp);
    if (f->dll_size != (size_t)n) re5_fatal("vk2", "geração de quadros: leitura de '%s' cortada", path);
}

static uint64_t refresh_period(void)
{
    const char *e = getenv("RE5_DISPLAY_RATES");
    int r[RE5_MAX_RATES], max = 0;
    const int n = e && *e ? re5_parse_rates(e, r) : 0;
    for (int i = 0; i < n; i++) if (r[i] > max) max = r[i];
    return max > 0 ? 1000000000ull / (uint64_t)max : 0;
}

void vk2_framegen_on_swapchain(vk_device *d)
{
    if (!vk2_framegen_requested()) return;
    vk2_framegen *f = d->fg;
    if (!f) {
        f = calloc(1, sizeof *f);
        if (!f) re5_fatal("vk2", "sem memória (geração de quadros)");
        load_dll(f);
        const char *fl = getenv("RE5VK2_FRAMEGEN_FLOW"), *q = getenv("RE5VK2_FRAMEGEN_QUALITY"), *hp = getenv("RE5VK2_FRAMEGEN_FP16");
        f->flow = fl && *fl ? (float)atof(fl) : 0.0f;
        if (f->flow != 0.0f && !(f->flow >= 0.25f && f->flow <= 1.0f)) re5_fatal("vk2", "RE5VK2_FRAMEGEN_FLOW=%s: use de 0.25 a 1", fl);
        f->perf = !(q && *q == '1');
        f->relaxed = !(hp && *hp == '0');
        f->refresh_ns = refresh_period();
        re5_mutex_init(&f->mu);
        re5_mutex_init(&f->swmu);
        re5_cond_init(&f->cv);
        VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        for (int i = 0; i < VK_SLOTS; i++) VK_CHECK(vkCreateSemaphore(d->dev, &si, NULL, &f->acq2[i]));
        for (int i = 0; i < NFENCE; i++) VK_CHECK(vkCreateFence(d->dev, &fi, NULL, &f->fence[i]));
        d->fg = f;
    }
    VkSurfaceCapabilitiesKHR caps;
    memset(&caps, 0, sizeof caps);
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d->phys, d->surface, &caps) != VK_SUCCESS) caps.minImageCount = d->nimages;
    f->depth = vk2_fg_queue_depth(d->nimages, caps.minImageCount);
    vk2_fg_pace_reset(&f->pace);
    f->stale = 0;
    if (!f->depth)
        RE5_WARN("vk2", "geração de quadros parada: a swapchain só deu %u imagens (mínimo da superfície: %u)", d->nimages, caps.minImageCount);
    else if (f->depth < QMAX)
        RE5_WARN("vk2", "geração de quadros: só %u imagens na swapchain (mínimo %u); o jogo vai esperar cada quadro ser mostrado", d->nimages,
                 caps.minImageCount);
}

/* ---- thread de apresentação própria ---- */

static void show(vk_device *d, vk2_framegen *f, uint32_t idx)
{
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &d->done[idx],
                           .swapchainCount = 1, .pSwapchains = &d->swap, .pImageIndices = &idx};
    re5_mutex_lock(&f->swmu);
    re5_mutex_lock(&d->qmu);
    const VkResult r = vkQueuePresentKHR(d->queue, &pi);
    re5_mutex_unlock(&d->qmu);
    re5_mutex_unlock(&f->swmu);
    if (r < 0 && r != VK_ERROR_OUT_OF_DATE_KHR && r != VK_ERROR_SURFACE_LOST_KHR) re5_fatal("vk2", "vkQueuePresentKHR -> %s", vk2_result(r));
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        re5_mutex_lock(&f->mu);
        f->stale = 1;
        re5_mutex_unlock(&f->mu);
    }
}

static void worker(void *arg)
{
    vk_device *d = arg;
    vk2_framegen *f = d->fg;
    re5_mutex_lock(&f->mu);
    for (;;) {
        while (!f->qn) re5_cond_wait_ms(&f->cv, &f->mu, 0xFFFFFFFFu);
        const fg_item it = f->q[f->qhead];
        re5_mutex_unlock(&f->mu);
        uint64_t gen_at = 0;
        if (it.gen >= 0) {
            /* A hora do gerado é quando ele fica pronto na GPU, não quando foi pedido: sem isto os dois chegariam juntos à tela
             * sempre que a GPU é o limite. */
            VK_CHECK(vkWaitForFences(d->dev, 1, &it.fence, VK_TRUE, UINT64_MAX));
            show(d, f, (uint32_t)it.gen);
            const uint64_t shown = gen_at = re5_stat_now_ns();
            re5_mutex_lock(&f->mu);
            /* atrasado = o próximo já saiu da GPU. Só estar na fila não conta: com a GPU no limite sempre há um esperando por ela */
            const fg_item *nx = f->qn > 1 ? &f->q[(f->qhead + 1u) % QMAX] : NULL;
            const int behind = nx && nx->gen >= 0 && vkGetFenceStatus(d->dev, nx->fence) == VK_SUCCESS;
            if (f->last_real && shown - f->last_real < VK2_FG_GAP_NS) f->sum_a += shown - f->last_real;
            re5_mutex_unlock(&f->mu);
            const uint64_t at = vk2_fg_pace_real_at(shown, it.hold, behind), now = re5_stat_now_ns();
            if (at > now) re5_host_sleep_us((at - now) / 1000u);
        }
        show(d, f, it.real);
        const uint64_t real_at = re5_stat_now_ns();
        re5_mutex_lock(&f->mu);
        if (it.gen >= 0) { f->sum_b += real_at - gen_at; f->n_ab++; }
        f->last_real = real_at;
        f->qhead = (f->qhead + 1u) % QMAX;
        f->qn--;
        re5_cond_broadcast(&f->cv);
    }
}

static int wait_queue(vk2_framegen *f, uint32_t max)
{
    re5_mutex_lock(&f->mu);
    while (f->qn > max) re5_cond_wait_ms(&f->cv, &f->mu, 0xFFFFFFFFu);
    const int stale = f->stale;
    if (!f->qn) f->stale = 0;
    re5_mutex_unlock(&f->mu);
    return stale;
}

void vk2_framegen_drain(vk_device *d) { if (d->fg) wait_queue(d->fg, 0); }

void vk2_framegen_push(vk_device *d, uint32_t real, int gen)
{
    vk2_framegen *f = d->fg;
    fg_item it = {.real = real, .gen = gen, .hold = vk2_fg_pace_hold(&f->pace)};
    if (gen >= 0) {
        /* envio vazio com fence: sinaliza quando tudo o que veio antes (o quadro e o gerado) acabou. São QMAX + 1 fences e no máximo
         * QMAX - 1 itens na fila aqui: esta já foi usada. */
        it.fence = f->fence[f->fence_at];
        f->fence_at = (f->fence_at + 1u) % NFENCE;
        VK_CHECK(vkResetFences(d->dev, 1, &it.fence));
        re5_mutex_lock(&d->qmu);
        const VkResult r = vkQueueSubmit(d->queue, 0, NULL, it.fence);
        re5_mutex_unlock(&d->qmu);
        VK_CHECK(r);
    }
    re5_mutex_lock(&f->mu);
    if (f->qn >= QMAX) re5_fatal("vk2", "geração de quadros: fila de apresentação cheia");
    f->q[(f->qhead + f->qn) % QMAX] = it;
    f->qn++;
    if (!f->started) {
        f->started = 1;
        if (re5_host_thread_start(worker, d, 256 * 1024) != 0) re5_fatal("vk2", "thread de apresentação da geração de quadros não criada");
    }
    re5_cond_broadcast(&f->cv);
    re5_mutex_unlock(&f->mu);
}

/* ---- thread do jogo ---- */

int vk2_framegen_begin(vk_device *d, const vk_image *bb)
{
    vk2_framegen *f = d->fg;
    if (!f) return 0;
    if (!f->g || f->w != bb->w || f->h != bb->h || f->fmt != bb->vkf) {
        vk2_flush(d, 1);
        vk2_framegen_drain(d);
        re5_mutex_lock(&d->qmu);
        vkDeviceWaitIdle(d->dev);
        re5_mutex_unlock(&d->qmu);
        vk2_fg_graph_free(f->g);
        const vk2_fg_cfg c = {.w = bb->w, .h = bb->h, .flow = f->flow != 0.0f ? f->flow : vk2_fg_auto_flow(bb->h), .perf = f->perf,
                              .relaxed = f->relaxed, .r8 = d->features.shaderStorageImageExtendedFormats, .in_fmt = bb->vkf};
        char err[256];
        const uint64_t t0 = re5_stat_now_ns();
        f->g = vk2_fg_graph_new(d->phys, d->dev, d->pcache, f->dll, f->dll_size, &c, err, sizeof err);
        if (!f->g) re5_fatal("vk2", "geração de quadros: %s", err);
        f->w = bb->w;
        f->h = bb->h;
        f->fmt = bb->vkf;
        f->dview = VK_NULL_HANDLE;
        vk2_fg_pace_reset(&f->pace);
        RE5_INFO("vk2", "geração de quadros (EXPERIMENTAL): %ux%u, fluxo %.2f, modo %s, tela de %.0f Hz, fila %d, %.1f MB, preparo %.0f ms", c.w, c.h,
                 (double)c.flow, c.perf ? "desempenho" : "qualidade", f->refresh_ns ? 1e9 / (double)f->refresh_ns : 0.0, f->depth,
                 (double)vk2_fg_graph_bytes(f->g) / 1048576.0, (double)(re5_stat_now_ns() - t0) / 1e6);
    }
    return wait_queue(f, f->depth >= QMAX ? QMAX - 1 : 0);
}

VkResult vk2_framegen_acquire(vk_device *d, VkSemaphore sem, uint32_t *idx)
{
    vk2_framegen *f = d->fg;
    if (f) re5_mutex_lock(&f->swmu);
    const VkResult r = vkAcquireNextImageKHR(d->dev, d->swap, UINT64_MAX, sem, VK_NULL_HANDLE, idx);
    if (f) re5_mutex_unlock(&f->swmu);
    return r;
}

static void summary(vk2_framegen *f, uint64_t now)
{
    if (!f->log_at) f->log_at = now;
    if (now - f->log_at < 10000000000ull) return;
    const double s = (double)(now - f->log_at) / 1e9;
    re5_mutex_lock(&f->mu);
    const double k = f->n_ab ? 1e-6 / f->n_ab : 0.0, a = (double)f->sum_a * k, b = (double)f->sum_b * k;
    f->sum_a = f->sum_b = 0;
    f->n_ab = 0;
    re5_mutex_unlock(&f->mu);
    RE5_INFO("vk2", "geração de quadros: %.1f reais/s + %.1f gerados/s; espaço real-gerado %.1f ms, gerado-real %.1f ms (sem gerar: %u por histórico, "
                    "%u lento demais, %u já perto da taxa da tela)", f->n_real / s, f->n_gen / s, a, b, f->n_why[VK2_FG_NO_HISTORY],
             f->n_why[VK2_FG_TOO_SLOW], f->n_why[VK2_FG_TOO_FAST]);
    f->log_at = now;
    f->n_real = f->n_gen = 0;
    memset(f->n_why, 0, sizeof f->n_why);
}

int vk2_framegen_record(vk_device *d, VkCommandBuffer cb, vk_image *bb)
{
    vk2_framegen *f = d->fg;
    if (!f || !f->depth) return 0;
    const uint64_t now = re5_stat_now_ns();
    const vk2_fg_why why = vk2_fg_pace_frame(&f->pace, now, f->refresh_ns, VK2_FG_HISTORY);
    summary(f, now);
    f->n_real++;
    f->n_why[why]++;
    if (why == VK2_FG_TOO_SLOW || why == VK2_FG_TOO_FAST) return 0;
    const int gen = why == VK2_FG_OK;

    /* o que o envio anterior ainda lê destas imagens: compute e a cópia do gerado para a tela */
    VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    const VkPipelineStageFlags cs = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, tr = VK_PIPELINE_STAGE_TRANSFER_BIT, fs = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    vkCmdPipelineBarrier(cb, cs | tr | fs, cs | tr, 0, 1, &mb, 0, NULL, 0, NULL);
    vk2_fg_graph_prepare(f->g, cb);
    const VkImageLayout src = vk2_layout_general() ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vk2_img_transition(d, cb, bb, 0, 1, 0, 1, src, 0);
    const VkImageCopy cp = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                            .extent = {bb->w, bb->h, 1}};
    vkCmdCopyImage(cb, bb->image, src, vk2_fg_graph_input(f->g), VK_IMAGE_LAYOUT_GENERAL, 1, &cp);
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, tr, cs, 0, 1, &mb, 0, NULL, 0, NULL);
    vk2_fg_graph_analyze(f->g, cb);
    if (!gen) return 0;
    vk2_fg_graph_generate(f->g, cb);
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, cs, tr | fs, 0, 1, &mb, 0, NULL, 0, NULL);
    return 1;
}

int vk2_framegen_acquire_second(vk_device *d, uint32_t *idx)
{
    vk2_framegen *f = d->fg;
    const VkResult r = vk2_framegen_acquire(d, f->acq2[d->cur], idx);
    if (r < 0) {   /* a swapchain acabou de ficar velha: só o real neste quadro (o present dele diz o mesmo e ela é recriada) */
        if (r != VK_ERROR_OUT_OF_DATE_KHR && r != VK_ERROR_SURFACE_LOST_KHR) re5_fatal("vk2", "vkAcquireNextImageKHR (gerado) -> %s", vk2_result(r));
        return 0;
    }
    d->fg_wait = f->acq2[d->cur];
    d->fg_signal = d->done[*idx];
    f->n_gen++;
    return 1;
}

vk2_framegen_src vk2_framegen_output(vk_device *d)
{
    vk2_framegen_src s = {.w = d->fg->w, .h = d->fg->h};
    s.image = vk2_fg_graph_output(d->fg->g, &s.view);
    return s;
}

void vk2_framegen_draw(vk_device *d, VkCommandBuffer cb, VkImageView target)
{
    vk2_framegen *f = d->fg;
    const vk2_framegen_src g = vk2_framegen_output(d);
    if (!f->dpool) {
        VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
        VkDescriptorPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps};
        VK_CHECK(vkCreateDescriptorPool(d->dev, &ci, NULL, &f->dpool));
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = f->dpool, .descriptorSetCount = 1,
                                          .pSetLayouts = &d->present_dsl};
        VK_CHECK(vkAllocateDescriptorSets(d->dev, &ai, &f->dset));
    }
    if (f->dview != g.view) {   /* só muda com a cadeia, que é refeita com o device ocioso */
        VkDescriptorImageInfo ii = {.sampler = d->present_sampler, .imageView = g.view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = f->dset, .descriptorCount = 1,
                                  .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii};
        vkUpdateDescriptorSets(d->dev, 1, &w, 0, NULL);
        f->dview = g.view;
    }
    vk2_pass pass = {.ncolor = 1};
    pass.color[0] = (vk2_att){d->swap_format, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
                              VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkRenderPass rp = vk2_render_pass(&pass);
    VkRenderPassBeginInfo rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp,
                                 .framebuffer = vk2_framebuffer(rp, &target, 1, d->swap_extent), .renderArea = {{0, 0}, d->swap_extent}};
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d->present_pipe);
    const VkViewport v = {0.0f, 0.0f, (float)d->swap_extent.width, (float)d->swap_extent.height, 0.0f, 1.0f};
    const VkRect2D sc = {{0, 0}, d->swap_extent};
    vkCmdSetViewport(cb, 0, 1, &v);
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d->present_layout, 0, 1, &f->dset, 0, NULL);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(cb);
}
