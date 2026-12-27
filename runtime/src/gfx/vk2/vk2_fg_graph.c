/* vk2_fg_graph.c - ver vk2_fg_graph.h. */
#include "vk2_fg_graph.h"

#include <stdio.h>

#include "vk2_fg_dll.h"
#include "vk2_fg_dxbc.h"
#include "vk2_fg_spv.h"

#define LEVELS 7
#define MAX_IMG 288
#define MAX_PASS 104        /* 100 da cadeia + a correção do HUD */
#define VARIANTS 6          /* 2 entradas x 3 posições do anel de características */
#define NO_STORAGE (1u << 31)   /* imagem só amostrada (entrada: o formato do back buffer pode não ser gravável) */

typedef struct { VkImage img; vk2_alloc mem; VkImageView view; VkFormat fmt; uint32_t w, h; } fg_img;

/* Uma imagem ligada a um passe pode mudar com o quadro: v[k] para o quadro f = k mod VARIANTS. */
typedef struct { const fg_img *v[VARIANTS]; } fg_ref;

typedef struct { VkDescriptorSetLayout dsl; VkPipelineLayout layout; VkPipeline pipe; vk2_fg_refl r; } fg_shader;
typedef struct { const fg_shader *s; VkDescriptorSet set[VARIANTS]; uint32_t gx, gy; int barrier; } fg_pass;

struct vk2_fg_graph {
    VkDevice dev;
    vk2_fg_cfg cfg;
    fg_img img[MAX_IMG];
    uint32_t nimg;
    fg_shader sh[49];       /* recurso 255 + i; o último é o fg_still (nosso) */
    VkSampler smp[3];       /* 0: borda preta, 1: borda branca, 2: repete a beirada */
    VkBuffer ubo;
    vk2_alloc ubo_mem;
    VkDeviceSize ubo_step;
    VkDescriptorPool pool;
    fg_pass pass[MAX_PASS];
    uint32_t npass, first_gen;   /* passes [0, first_gen) = análise */
    uint32_t frame;              /* quadros reais já analisados */
    const fg_img *in[2], *out, *zero;
    int ready;                   /* imagens já em GENERAL e zeradas */
    uint64_t bytes;
    char *err;
    size_t errsz;
    int bad;
};

enum { U_BASE = 0, U_MID, U_MID_FIRST, U_MID_FIRST_S, U_COUNT };   /* conteúdos do bloco de constantes */

typedef struct {
    uint32_t input_offset[2], first_iter, first_iter_s, color_kind, hdr;
    float inv_scale, timestamp, ui_threshold;
    uint32_t pad[3];
} fg_consts;
_Static_assert(sizeof(fg_consts) == 48, "constantes: 3 registradores");

static uint32_t max1(uint32_t v) { return v ? v : 1u; }

static const fg_img *image(vk2_fg_graph *g, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags extra)
{
    if (g->nimg == MAX_IMG) re5_fatal("vk2", "geração de quadros: imagens demais");
    fg_img *m = &g->img[g->nimg++];
    const int input = extra == NO_STORAGE;
    const VkImageUsageFlags stor = input ? 0 : VK_IMAGE_USAGE_STORAGE_BIT;
    if (input) extra = 0;
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
                            .extent = {max1(w), max1(h), 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | extra | stor,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    m->img = vk2_mem_image_create(&ci, "re5vk.framegen", &m->mem);
    m->fmt = fmt;
    m->w = ci.extent.width;
    m->h = ci.extent.height;
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = m->img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = fmt, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (input) vi.components.a = VK_COMPONENT_SWIZZLE_ONE;   /* back buffer X8R8G8B8: o alfa é lixo */
    VK_CHECK(vkCreateImageView(g->dev, &vi, NULL, &m->view));
    g->bytes += (uint64_t)m->w * m->h * (fmt == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : fmt == VK_FORMAT_R8_UNORM ? 1 : 4);
    return m;
}

static fg_ref one(const fg_img *m)
{
    fg_ref r;
    for (int i = 0; i < VARIANTS; i++) r.v[i] = m;
    return r;
}

/* anel de 3: a posição (quadro + back) mod 3 */
static fg_ref ring(const fg_img *const r[3], uint32_t back)
{
    fg_ref x;
    for (uint32_t i = 0; i < VARIANTS; i++) x.v[i] = r[(i + back) % 3];
    return x;
}

/* Layout e pipeline a partir de s->r e do SPIR-V. */
static void finish(vk2_fg_graph *g, fg_shader *s, VkPipelineCache pc, const uint32_t *spv, size_t nw)
{
    VkDescriptorSetLayoutBinding b[1 + 2 + 12 + 7];
    uint32_t nb = 0;
#define ADD(bind, ty)                                                                                              \
    b[nb++] = (VkDescriptorSetLayoutBinding){.binding = (bind), .descriptorType = (ty), .descriptorCount = 1,      \
                                             .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}
    if (s->r.cb) ADD(VK2_FG_B_CB, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    for (uint32_t i = 0; i < s->r.samp; i++) ADD(VK2_FG_B_SAMP + i, VK_DESCRIPTOR_TYPE_SAMPLER);
    for (uint32_t i = 0; i < s->r.srv; i++) ADD(VK2_FG_B_SRV + i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    for (uint32_t i = 0; i < s->r.uav; i++) ADD(VK2_FG_B_UAV + i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
#undef ADD
    VkDescriptorSetLayoutCreateInfo lci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = nb, .pBindings = b};
    VK_CHECK(vkCreateDescriptorSetLayout(g->dev, &lci, NULL, &s->dsl));
    VkPipelineLayoutCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &s->dsl};
    VK_CHECK(vkCreatePipelineLayout(g->dev, &pci, NULL, &s->layout));
    VkShaderModuleCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = nw * 4, .pCode = spv};
    VkShaderModule mod;
    VK_CHECK(vkCreateShaderModule(g->dev, &sci, NULL, &mod));
    VkComputePipelineCreateInfo cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                       .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = mod, .pName = "main"},
                                       .layout = s->layout};
    VK_CHECK(vkCreateComputePipelines(g->dev, pc, 1, &cpi, NULL, &s->pipe));
    vkDestroyShaderModule(g->dev, mod, NULL);
}

static const fg_shader *shader(vk2_fg_graph *g, const vk2_fg_dll *dll, VkPipelineCache pc, uint32_t id, uint32_t fmt, uint32_t nsmp,
                               uint32_t nsrv, uint32_t nuav)
{
    fg_shader *s = &g->sh[id - 255u];
    if (g->bad || s->pipe) return s;
    size_t n;
    char why[160];
    const uint8_t *code = vk2_fg_dll_rcdata(dll, id, &n);
    uint32_t *spv = NULL;
    size_t nw = 0;
    if (!code) {
        snprintf(g->err, g->errsz, "a Lossless.dll não tem o shader %u (versão sem LSFG 3.1?)", (unsigned)id);
        g->bad = 1;
        return s;
    }
    if (vk2_fg_dxbc_to_spirv(code, n, fmt, g->cfg.relaxed, g->cfg.max_inv, &spv, &nw, &s->r, why, sizeof why) != 0) {
        snprintf(g->err, g->errsz, "shader %u da Lossless.dll: %s", (unsigned)id, why);
        g->bad = 1;
        return s;
    }
    if (s->r.samp != nsmp || s->r.srv != nsrv || s->r.uav != nuav || (s->r.cb && s->r.cb_regs > 3)) {
        snprintf(g->err, g->errsz, "shader %u da Lossless.dll mudou de forma (%u/%u/%u, esperado %u/%u/%u): versão ainda não suportada",
                 (unsigned)id, s->r.samp, s->r.srv, s->r.uav, (unsigned)nsmp, (unsigned)nsrv, (unsigned)nuav);
        g->bad = 1;
        free(spv);
        return s;
    }
    finish(g, s, pc, spv, nw);
    free(spv);
    return s;
}

/* Acrescenta um dispatch. size/div = tamanho e pixels por grupo; barrier: espera o que foi gravado antes. */
static void pass(vk2_fg_graph *g, const fg_shader *s, int barrier, int ubo, const int *smp, const fg_ref *in, const fg_ref *out,
                 uint32_t w, uint32_t h, uint32_t div)
{
    if (g->bad) return;
    if (g->npass == MAX_PASS) re5_fatal("vk2", "geração de quadros: passes demais");
    fg_pass *p = &g->pass[g->npass++];
    p->s = s;
    p->barrier = barrier;
    p->gx = (w + div - 1) / div;
    p->gy = (h + div - 1) / div;
    VkDescriptorSetLayout ls[VARIANTS];
    for (int i = 0; i < VARIANTS; i++) ls[i] = s->dsl;
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = g->pool,
                                      .descriptorSetCount = VARIANTS, .pSetLayouts = ls};
    VK_CHECK(vkAllocateDescriptorSets(g->dev, &ai, p->set));
    for (int v = 0; v < VARIANTS; v++) {
        VkDescriptorBufferInfo bi = {g->ubo, g->ubo_step * (VkDeviceSize)ubo, sizeof(fg_consts)};
        VkDescriptorImageInfo ii[2 + 12 + 7];
        VkWriteDescriptorSet wr[1 + 2 + 12 + 7];
        uint32_t nw = 0, ni = 0;
#define WR(bind, ty, bufi, imgi)                                                                                   \
    wr[nw++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = p->set[v],        \
                                      .dstBinding = (bind), .descriptorCount = 1, .descriptorType = (ty),          \
                                      .pBufferInfo = (bufi), .pImageInfo = (imgi)}
        if (s->r.cb) WR(VK2_FG_B_CB, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &bi, NULL);
        for (uint32_t i = 0; i < s->r.samp; i++) {
            ii[ni] = (VkDescriptorImageInfo){.sampler = g->smp[smp[i]]};
            WR(VK2_FG_B_SAMP + i, VK_DESCRIPTOR_TYPE_SAMPLER, NULL, &ii[ni]);
            ni++;
        }
        for (uint32_t i = 0; i < s->r.srv; i++) {
            ii[ni] = (VkDescriptorImageInfo){.imageView = in[i].v[v]->view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
            WR(VK2_FG_B_SRV + i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, NULL, &ii[ni]);
            ni++;
        }
        for (uint32_t i = 0; i < s->r.uav; i++) {
            ii[ni] = (VkDescriptorImageInfo){.imageView = out[i].v[v]->view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
            WR(VK2_FG_B_UAV + i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, NULL, &ii[ni]);
            ni++;
        }
#undef WR
        vkUpdateDescriptorSets(g->dev, nw, wr, 0, NULL);
    }
}

static void build(vk2_fg_graph *g, const vk2_fg_dll *dll, VkPipelineCache pc)
{
    const vk2_fg_cfg *c = &g->cfg;
    const int P = c->perf;
    const uint32_t m = P ? 2u : 4u;      /* mapas de características por nível */
    const uint32_t t1n = P ? 1u : 2u;    /* temporários dos primeiros passes */
    const VkFormat F8 = VK_FORMAT_R8G8B8A8_UNORM, FF = VK_FORMAT_R16G16B16A16_SFLOAT, F1 = c->r8 ? VK_FORMAT_R8_UNORM : F8;
    const uint32_t S8 = VK2_FG_SPV_RGBA8, SF = VK2_FG_SPV_RGBA16F, S1 = c->r8 ? VK2_FG_SPV_R8 : S8;
    static const int s0[2] = {0, 2}, s1[2] = {1, 2}, edge[2] = {2, 2};
#define SH(q, p, fmt, a, b, d) shader(g, dll, pc, P ? (p) : (q), fmt, a, b, d)
    const uint32_t fw = max1((uint32_t)((float)c->w * c->flow)), fh = max1((uint32_t)((float)c->h * c->flow));
    fg_ref in[12], out[7];

    g->zero = image(g, 1, 1, F8, 0);
    for (int i = 0; i < 2; i++) g->in[i] = image(g, c->w, c->h, c->in_fmt, NO_STORAGE);
    g->out = image(g, c->w, c->h, F8, VK_IMAGE_USAGE_TRANSFER_SRC_BIT);

    /* pirâmide de luminância */
    const fg_img *mip[LEVELS];
    for (uint32_t k = 0; k < LEVELS; k++) out[k] = one(mip[k] = image(g, fw >> k, fh >> k, F1, 0));
    for (uint32_t v = 0; v < VARIANTS; v++) in[0].v[v] = g->in[v % 2];
    pass(g, SH(255, 255, S1, 1, 1, 7), 0, U_BASE, s0, in, out, fw, fh, 64);

    /* características por nível, num anel de 3 quadros: os níveis são independentes, uma barreira por passo */
    const fg_img *feat[LEVELS][4][3], *a1[LEVELS][2], *a2[LEVELS][2], *a3[LEVELS][4];
    uint32_t qw[LEVELS], qh[LEVELS], hw[LEVELS], hh[LEVELS];
    for (uint32_t k = 0; k < LEVELS; k++) {
        hw[k] = (mip[k]->w + 1) >> 1;
        hh[k] = (mip[k]->h + 1) >> 1;
        qw[k] = (hw[k] + 1) >> 1;
        qh[k] = (hh[k] + 1) >> 1;
        for (uint32_t i = 0; i < t1n; i++) {
            a1[k][i] = image(g, hw[k], hh[k], F8, 0);
            a2[k][i] = image(g, hw[k], hh[k], F8, 0);
        }
        for (uint32_t i = 0; i < m; i++) {
            a3[k][i] = image(g, qw[k], qh[k], F8, 0);
            for (int r = 0; r < 3; r++) feat[k][i][r] = image(g, qw[k], qh[k], F8, 0);
        }
    }
    for (int step = 0; step < 4; step++)
        for (uint32_t k = 0; k < LEVELS; k++) {
            const int bar = k == 0;
            if (step == 0) {
                in[0] = one(mip[k]);
                for (uint32_t i = 0; i < t1n; i++) out[i] = one(a1[k][i]);
                pass(g, SH(267, 290, S8, 1, 1, t1n), bar, U_BASE, s0, in, out, hw[k], hh[k], 8);
            } else if (step == 1) {
                for (uint32_t i = 0; i < t1n; i++) { in[i] = one(a1[k][i]); out[i] = one(a2[k][i]); }
                pass(g, SH(268, 291, S8, 1, t1n, t1n), bar, U_BASE, s0, in, out, hw[k], hh[k], 8);
            } else if (step == 2) {
                for (uint32_t i = 0; i < t1n; i++) in[i] = one(a2[k][i]);
                for (uint32_t i = 0; i < m; i++) out[i] = one(a3[k][i]);
                pass(g, SH(269, 292, S8, 1, t1n, m), bar, U_BASE, s0, in, out, qw[k], qh[k], 8);
            } else {
                for (uint32_t i = 0; i < m; i++) { in[i] = one(a3[k][i]); out[i] = ring(feat[k][i], 0); }
                pass(g, SH(270, 293, S8, 1, m, m), bar, U_BASE, s0, in, out, qw[k], qh[k], 8);
            }
        }
    g->first_gen = g->npass;

    /* mudança no tempo, dos três últimos quadros do nível 0 */
    const fg_img *b[2][2], *bo[6];
    const uint32_t bw = qw[0], bh = qh[0];
    for (int t = 0; t < 2; t++) for (int i = 0; i < 2; i++) b[t][i] = image(g, bw, bh, F8, 0);
    for (uint32_t i = 0; i < 6; i++) bo[i] = image(g, bw >> i, bh >> i, F1, 0);
    for (uint32_t i = 0; i < m; i++) {
        in[i] = ring(feat[0][i], 1);           /* f-2 */
        in[m + i] = ring(feat[0][i], 2);       /* f-1 */
        in[2 * m + i] = ring(feat[0][i], 0);   /* f */
    }
    for (int i = 0; i < 2; i++) out[i] = one(b[0][i]);
    pass(g, SH(275, 298, S8, 1, 3 * m, 2), 1, U_BASE, s1, in, out, bw, bh, 8);
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 2; i++) { in[i] = one(b[k & 1][i]); out[i] = one(b[~k & 1][i]); }
        const uint32_t q = 276u + (uint32_t)k, p = 299u + (uint32_t)k;
        pass(g, SH(q, p, S8, 1, 2, 2), 1, U_BASE, s0, in, out, bw, bh, 8);
    }
    for (int i = 0; i < 2; i++) in[i] = one(b[1][i]);
    for (int i = 0; i < 6; i++) out[i] = one(bo[i]);
    pass(g, SH(279, 302, S1, 1, 2, 6), 1, U_MID, s0, in, out, bw, bh, 32);

    /* movimento, do nível mais grosso ao mais fino; nos 3 mais finos, também a correção (d) ao lado do fluxo (y) */
    const fg_img *flow = NULL, *d1 = NULL, *d2 = NULL;
    for (uint32_t i = 0; i < LEVELS; i++) {
        const uint32_t k = LEVELS - 1 - i, w = qw[k], h = qh[k];
        const int fine = i >= 4;
        const fg_img *prev = flow ? flow : g->zero, *pd1 = d1 ? d1 : g->zero, *pd2 = d2 ? d2 : g->zero, *beta = bo[k < 5 ? k : 5];
        const fg_img *t[3][2][4], *o_y = image(g, w, h, FF, 0), *o_1 = NULL, *o_2 = NULL;
        for (int q = 0; q < 2; q++)          /* cadeias y e d, cada uma com dois jogos de temporários */
            for (int s = 0; s < 2; s++)
                for (uint32_t j = 0; j < (s == 0 && m < 3 ? 3u : m); j++) t[q][s][j] = q && !fine ? NULL : image(g, w, h, F8, 0);
        if (fine) {
            for (int s = 0; s < 2; s++) for (uint32_t j = 0; j < t1n; j++) t[2][s][j] = image(g, w, h, F8, 0);
            o_1 = image(g, w, h, FF, 0);
            o_2 = image(g, w, h, FF, 0);
        }
        const int uy = flow ? U_MID : U_MID_FIRST, ud = i > 4 ? U_MID : U_MID_FIRST_S;
        for (int step = 0; step < 5; step++) {
            int bar = 1;
            for (int q = 0; q <= fine; q++, bar = 0) {
                const fg_img *const *A = t[q][0], *const *B = t[q][1], *opt = q ? (d1 ? prev : g->zero) : prev;
                if (step == 0) {
                    for (uint32_t j = 0; j < m; j++) { in[j] = ring(feat[k][j], 2); in[m + j] = ring(feat[k][j], 0); }
                    in[2 * m] = one(opt);
                    for (int j = 0; j < 3; j++) out[j] = one(A[j]);
                    pass(g, SH(257, 280, S8, 2, 2 * m + 1, 3), bar, q ? ud : uy, s1, in, out, w, h, 8);
                } else if (step < 4) {
                    const uint32_t ni = step == 1 ? 3 : m, id = (uint32_t)step - 1u;
                    const fg_img *const *X = step & 1 ? A : B, *const *Y = step & 1 ? B : A;
                    for (uint32_t j = 0; j < ni; j++) in[j] = one(X[j]);
                    for (uint32_t j = 0; j < m; j++) out[j] = one(Y[j]);
                    pass(g, SH((q ? 263u : 259u) + id, (q ? 286u : 282u) + id, S8, 1, ni, m), bar, U_BASE, s0, in, out, w, h, 8);
                } else {
                    for (uint32_t j = 0; j < m; j++) in[j] = one(B[j]);
                    in[m] = one(opt);
                    in[m + 1] = one(beta);
                    out[0] = one(q ? o_1 : o_y);
                    pass(g, SH(q ? 266 : 262, q ? 289 : 285, SF, 2, m + 2, 1), bar, q ? ud : uy, s0, in, out, w, h, 8);
                }
            }
            if (!fine) continue;
            const fg_img *const *A = t[2][0], *const *B = t[2][1];
            if (step == 0) {
                for (uint32_t j = 0; j < m; j++) { in[j] = ring(feat[k][j], 2); in[m + j] = ring(feat[k][j], 0); }
                in[2 * m] = one(d1 ? prev : g->zero);
                in[2 * m + 1] = one(pd1);
                for (uint32_t j = 0; j < t1n; j++) out[j] = one(A[j]);
                pass(g, SH(258, 281, S8, 2, 2 * m + 2, t1n), 0, ud, s1, in, out, w, h, 8);
            } else if (step < 4) {
                for (uint32_t j = 0; j < t1n; j++) { in[j] = one((step & 1 ? A : B)[j]); out[j] = one((step & 1 ? B : A)[j]); }
                const uint32_t id = (uint32_t)step - 1u;
                pass(g, SH(271u + id, 294u + id, S8, 1, t1n, t1n), 0, U_BASE, s0, in, out, w, h, 8);
            } else {
                for (uint32_t j = 0; j < t1n; j++) in[j] = one(B[j]);
                in[t1n] = one(pd2);
                out[0] = one(o_2);
                pass(g, SH(274, 297, SF, 2, t1n + 1, 1), 0, ud, s0, in, out, w, h, 8);
            }
        }
        flow = o_y;
        d1 = o_1;
        d2 = o_2;
    }

    /* o quadro do meio: anterior, atual, movimento e correções */
    for (uint32_t v = 0; v < VARIANTS; v++) {
        in[0].v[v] = g->in[(v + 1) % 2];
        in[1].v[v] = g->in[v % 2];
    }
    in[2] = one(flow);
    in[3] = one(d1);
    in[4] = one(d2);
    out[0] = one(g->out);
    /* Os quadros são lidos repetindo a beirada (o lsfg-vk v1 usa borda preta): com borda, onde o movimento aponta para fora da tela
     * nos dois quadros saía um bloco preto no canto (bancada, 24/12/2026). */
    pass(g, SH(256, 256, S8, 2, 5, 1), 1, U_MID, edge, in, out, c->w, c->h, 16);
    if (g->bad) return;

    /* HUD parado: in[0] e in[1] continuam sendo o anterior e o atual */
    fg_shader *still = &g->sh[48];
    still->r = (vk2_fg_refl){.srv = 2, .uav = 1};
    finish(g, still, pc, k_fg_still_spv, sizeof k_fg_still_spv / 4);
    pass(g, still, 1, U_BASE, edge, in, out, c->w, c->h, 8);
#undef SH
}

vk2_fg_graph *vk2_fg_graph_new(VkPhysicalDevice phys, VkDevice dev, VkPipelineCache pc, const uint8_t *dll, size_t dll_size,
                               const vk2_fg_cfg *cfg, char *err, size_t errsz)
{
    vk2_fg_dll d;
    if (vk2_fg_dll_open(&d, dll, dll_size, err, errsz) != 0) return NULL;
    if (!cfg->w || !cfg->h || !(cfg->flow >= 0.25f && cfg->flow <= 1.0f)) {
        snprintf(err, errsz, "configuração inválida (%ux%u, fluxo %.2f)", (unsigned)cfg->w, (unsigned)cfg->h, (double)cfg->flow);
        return NULL;
    }
    /* O Vulkan só garante 4 imagens de escrita por estágio; a cadeia usa 7. Grupos grandes o tradutor divide (vk2_fg_dxbc.h). */
    VkPhysicalDeviceProperties pr;
    vkGetPhysicalDeviceProperties(phys, &pr);
    const VkPhysicalDeviceLimits *l = &pr.limits;
    if (l->maxPerStageDescriptorStorageImages < 7 || l->maxPerStageDescriptorSampledImages < 12) {
        snprintf(err, errsz, "a GPU '%s' não tem os limites de compute necessários (imagens de escrita por estágio: %u de 7)",
                 pr.deviceName, l->maxPerStageDescriptorStorageImages);
        return NULL;
    }
    vk2_fg_graph *g = calloc(1, sizeof *g);
    if (!g) re5_fatal("vk2", "sem memória (geração de quadros)");
    g->dev = dev;
    g->cfg = *cfg;
    if (!g->cfg.max_inv || g->cfg.max_inv > l->maxComputeWorkGroupInvocations) g->cfg.max_inv = l->maxComputeWorkGroupInvocations;
    g->err = err;
    g->errsz = errsz;

    const VkDeviceSize al = pr.limits.minUniformBufferOffsetAlignment;
    g->ubo_step = (sizeof(fg_consts) + al - 1) / al * al;
    VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = g->ubo_step * U_COUNT,
                              .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT};
    g->ubo = vk2_mem_buffer_create(&bci, VK2_MEM_HOST, "re5vk.framegen_ubo", &g->ubo_mem);
    for (int i = 0; i < U_COUNT; i++) {
        const fg_consts k = {.first_iter = i == U_MID_FIRST, .first_iter_s = i == U_MID_FIRST_S, .inv_scale = 1.0f / cfg->flow,
                             .timestamp = i == U_BASE ? 0.0f : 0.5f, .ui_threshold = 0.5f};
        memcpy(g->ubo_mem.map + g->ubo_step * (VkDeviceSize)i, &k, sizeof k);
    }
    for (int i = 0; i < 3; i++) {
        const VkSamplerAddressMode am = i == 2 ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        VkSamplerCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
                                   .addressModeU = am, .addressModeV = am, .addressModeW = am,
                                   .borderColor = i == 1 ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK};
        VK_CHECK(vkCreateSampler(dev, &sci, NULL, &g->smp[i]));
    }
    const uint32_t sets = MAX_PASS * VARIANTS;
    VkDescriptorPoolSize ps[4] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, sets}, {VK_DESCRIPTOR_TYPE_SAMPLER, sets * 2},
                                  {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sets * 6}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, sets * 4}};
    VkDescriptorPoolCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = sets, .poolSizeCount = 4, .pPoolSizes = ps};
    VK_CHECK(vkCreateDescriptorPool(dev, &dci, NULL, &g->pool));
    build(g, &d, pc);
    if (g->bad) {
        vk2_fg_graph_free(g);
        return NULL;
    }
    return g;
}

void vk2_fg_graph_free(vk2_fg_graph *g)
{
    if (!g) return;
    for (uint32_t i = 0; i < g->nimg; i++) {
        vkDestroyImageView(g->dev, g->img[i].view, NULL);
        vk2_mem_image_destroy(g->img[i].img, &g->img[i].mem);
    }
    for (int i = 0; i < 49; i++) {
        vkDestroyPipeline(g->dev, g->sh[i].pipe, NULL);
        vkDestroyPipelineLayout(g->dev, g->sh[i].layout, NULL);
        vkDestroyDescriptorSetLayout(g->dev, g->sh[i].dsl, NULL);
    }
    for (int i = 0; i < 3; i++) vkDestroySampler(g->dev, g->smp[i], NULL);
    vkDestroyDescriptorPool(g->dev, g->pool, NULL);
    if (g->ubo) vk2_mem_buffer_destroy(g->ubo, &g->ubo_mem);
    free(g);
}

VkImage vk2_fg_graph_input(vk2_fg_graph *g) { return g->in[g->frame % 2]->img; }

VkImage vk2_fg_graph_output(const vk2_fg_graph *g, VkImageView *view)
{
    if (view) *view = g->out->view;
    return g->out->img;
}

uint64_t vk2_fg_graph_bytes(const vk2_fg_graph *g) { return g->bytes; }

/* Tudo em GENERAL e zerado: o histórico começa preto, e os descritores já valem. */
void vk2_fg_graph_prepare(vk2_fg_graph *g, VkCommandBuffer cb)
{
    if (g->ready) return;
    g->ready = 1;
    VkImageMemoryBarrier *b = calloc(g->nimg, sizeof *b);
    if (!b) re5_fatal("vk2", "sem memória (geração de quadros)");
    const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (uint32_t i = 0; i < g->nimg; i++)
        b[i] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                      .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                      .image = g->img[i].img, .subresourceRange = all};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, g->nimg, b);
    free(b);
    const VkClearColorValue black = {{0, 0, 0, 0}};
    for (uint32_t i = 0; i < g->nimg; i++) vkCmdClearColorImage(cb, g->img[i].img, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &all);
    VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0,
                         NULL, 0, NULL);
}

static void run(vk2_fg_graph *g, VkCommandBuffer cb, uint32_t from, uint32_t to, uint32_t v)
{
    const VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    VkPipeline bound = VK_NULL_HANDLE;
    for (uint32_t i = from; i < to; i++) {
        const fg_pass *p = &g->pass[i];
        if (p->barrier)
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        if (bound != p->s->pipe) vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, bound = p->s->pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p->s->layout, 0, 1, &p->set[v], 0, NULL);
        vkCmdDispatch(cb, p->gx, p->gy, 1);
    }
}

void vk2_fg_graph_analyze(vk2_fg_graph *g, VkCommandBuffer cb)
{
    run(g, cb, 0, g->first_gen, g->frame % VARIANTS);
    g->frame++;
}

void vk2_fg_graph_generate(vk2_fg_graph *g, VkCommandBuffer cb)
{
    if (!g->frame) re5_fatal("vk2", "geração de quadros sem nenhum quadro analisado");
    run(g, cb, g->first_gen, g->npass, (g->frame - 1u) % VARIANTS);
}
