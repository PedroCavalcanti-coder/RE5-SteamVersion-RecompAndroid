/*
 * fg_bench.c - a geração de quadros do vk2 (vk2_fg_graph.c) sem o jogo: custo na GPU e qualidade numa cena sintética.
 *
 *   fg_bench <Lossless.dll> [largura altura] [fluxo 0.25-1] [desempenho 0|1] [gpu] [precisao minima 0|1] [quadros] [saida.ppm]
 *
 * A cena anda num ritmo conhecido, então o quadro do meio verdadeiro existe: compara-se com ele (PSNR em dB, maior = melhor) o
 * quadro gerado, a repetição do anterior e a média simples dos dois. A DLL é a do próprio jogador: nada dela é gravado.
 * FG_MAX_INV=512 imita o limite de invocações por grupo da Mali-G68. Celular: tools/framegen/rodar.sh.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#include "../../runtime/src/gfx/vk2/vk2_fg_graph.h"

#define VK_DEFINE(name) PFN_##name name;
PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
VK_INSTANCE_FNS(VK_DEFINE)
VK_DEVICE_FNS(VK_DEFINE)

static VkDevice D;
static VkPhysicalDeviceMemoryProperties MP;
static PFN_vkCreateImage p_ci; static PFN_vkDestroyImage p_di; static PFN_vkGetImageMemoryRequirements p_ri; static PFN_vkBindImageMemory p_bi;
static PFN_vkCreateBuffer p_cb; static PFN_vkDestroyBuffer p_db; static PFN_vkGetBufferMemoryRequirements p_rb; static PFN_vkBindBufferMemory p_bb;
static PFN_vkAllocateMemory p_am; static PFN_vkFreeMemory p_fm; static PFN_vkMapMemory p_mm;

const char *vk2_result(VkResult r) { static char s[16]; snprintf(s, sizeof s, "%d", (int)r); return s; }
void re5_fatal(const char *ch, const char *f, ...) { va_list a; va_start(a, f); printf("ERRO %s: ", ch); vprintf(f, a); puts(""); exit(1); }
void re5_log(re5_log_level l, const char *ch, const char *f, ...) { (void)l; (void)ch; va_list a; va_start(a, f); vprintf(f, a); puts(""); }

static VkDeviceMemory mem(const VkMemoryRequirements *r, int host, uint8_t **map)
{
    const VkMemoryPropertyFlags want = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    for (uint32_t i = 0; i < MP.memoryTypeCount; i++)
        if (r->memoryTypeBits >> i & 1 && (MP.memoryTypes[i].propertyFlags & want) == want) {
            VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = r->size, .memoryTypeIndex = i};
            VkDeviceMemory m;
            VK_CHECK(p_am(D, &ai, NULL, &m));
            if (host) VK_CHECK(p_mm(D, m, 0, VK_WHOLE_SIZE, 0, (void **)map));
            return m;
        }
    re5_fatal("bancada", "sem memória do tipo pedido");
}
VkImage vk2_mem_image_create(const VkImageCreateInfo *ci, const char *n, vk2_alloc *o)
{
    (void)n; VkImage i; VkMemoryRequirements r;
    VK_CHECK(p_ci(D, ci, NULL, &i)); p_ri(D, i, &r);
    VkDeviceMemory m = mem(&r, 0, NULL); VK_CHECK(p_bi(D, i, m, 0)); o->sub = (uint64_t)m; return i;
}
VkBuffer vk2_mem_buffer_create(const VkBufferCreateInfo *ci, int host, const char *n, vk2_alloc *o)
{
    (void)n; VkBuffer b; VkMemoryRequirements r;
    VK_CHECK(p_cb(D, ci, NULL, &b)); p_rb(D, b, &r);
    VkDeviceMemory m = mem(&r, host, &o->map); VK_CHECK(p_bb(D, b, m, 0)); o->sub = (uint64_t)m; return b;
}
void vk2_mem_image_destroy(VkImage i, vk2_alloc *a) { p_di(D, i, NULL); p_fm(D, (VkDeviceMemory)a->sub, NULL); }
void vk2_mem_buffer_destroy(VkBuffer b, vk2_alloc *a) { p_db(D, b, NULL); p_fm(D, (VkDeviceMemory)a->sub, NULL); }

/* ---- cena ---- */
static float h2(int x, int y) { uint32_t n = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u; n = (n ^ n >> 13) * 1274126177u; return (float)((n ^ n >> 16) & 0xFFFF) / 65535.0f; }
static float noise(float x, float y)
{
    const float fx = floorf(x), fy = floorf(y); float u = x - fx, v = y - fy; const int i = (int)fx, j = (int)fy;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    return (h2(i, j) * (1 - u) + h2(i + 1, j) * u) * (1 - v) + (h2(i, j + 1) * (1 - u) + h2(i + 1, j + 1) * u) * v;
}
/* fundo andando 1,25% da largura por quadro, um "personagem" cruzando no sentido contrário e um HUD parado */
static void scene(uint8_t *p, uint32_t w, uint32_t h, float t)
{
    const float s = 640.0f / (float)w, cx = 420.0f - 7.0f * t, cy = 190.0f + 20.0f * sinf(t * 0.35f);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++, p += 4) {
            const float X = (float)x * s, Y = (float)y * s, bx = X + 8.0f * t, by = Y + 1.5f * t;
            const float n = 0.5f * noise(bx / 40, by / 40) + 0.3f * noise(bx / 11, by / 11) + 0.2f * noise(bx / 4, by / 4);
            float r = n * 0.9f, g = n * 0.75f, b = n * 0.5f;
            const float dx = (X - cx) / 45.0f, dy = (Y - cy) / 90.0f;
            if (dx * dx + dy * dy < 1) { const float k = noise((X - cx) / 9 + 50, (Y - cy) / 9 + 50); r = 0.15f + 0.3f * k; g = 0.2f + 0.5f * k; b = 0.35f + 0.6f * k; }
            if (X > 24 && X < 150 && Y > 310 && Y < 335 && ((int)(X / 7) & 1 || Y < 314 || Y > 331)) r = g = b = 0.95f;
            p[0] = (uint8_t)(r * 255); p[1] = (uint8_t)(g * 255); p[2] = (uint8_t)(b * 255); p[3] = 255;
        }
}
static int hud(uint32_t x, uint32_t y, uint32_t w) { const float s = 640.0f / (float)w, X = (float)x * s, Y = (float)y * s; return X > 16 && X < 158 && Y > 302 && Y < 343; }
static double psnr(const uint8_t *a, const uint8_t *b, uint32_t w, uint32_t h, int only_hud)
{
    double e = 0; uint64_t n = 0;
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
        if (only_hud && !hud(x, y, w)) continue;
        for (int c = 0; c < 3; c++) { const double d = (double)a[(y * w + x) * 4 + (uint32_t)c] - b[(y * w + x) * 4 + (uint32_t)c]; e += d * d; n++; }
    }
    return e > 0 ? 10 * log10(255.0 * 255.0 * (double)n / e) : 99;
}

static int cmp(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double median(double *v, uint32_t n) { qsort(v, n, sizeof *v, cmp); return n ? v[n / 2] : 0; }

int main(int ac, char **av)
{
    if (ac < 2) { puts("uso: fg_bench <Lossless.dll> [largura altura] [fluxo] [desempenho] [gpu] [precisao minima] [quadros] [saida.ppm]"); return 2; }
#define ARG(i, def) (ac > (i) ? av[i] : (def))
    const uint32_t w = (uint32_t)atoi(ARG(2, "640")), h = (uint32_t)atoi(ARG(3, "360")), gpu = (uint32_t)atoi(ARG(6, "0"));
    uint32_t frames = (uint32_t)atoi(ARG(8, "40"));
    if (frames < 8) frames = 8;
    if (frames > 400) frames = 400;
    FILE *f = fopen(av[1], "rb");
    if (!f) { printf("não abriu %s\n", av[1]); return 1; }
    fseek(f, 0, SEEK_END); const size_t dn = (size_t)ftell(f); rewind(f);
    uint8_t *dll = malloc(dn);
    if (!dll || fread(dll, 1, dn, f) != dn) return 1;
    fclose(f);
#if defined(_WIN32)
    HMODULE l = LoadLibraryA("vulkan-1.dll");
    if (l) vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(l, "vkGetInstanceProcAddr");
#else
    extern VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL bench_gipa(VkInstance, const char *) __asm__("vkGetInstanceProcAddr");
    vkGetInstanceProcAddr = bench_gipa;
#endif
    if (!vkGetInstanceProcAddr) { puts("sem Vulkan"); return 1; }
    VkInstance I;
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1};
    const char *layer = "VK_LAYER_KHRONOS_validation";
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app, .enabledLayerCount = getenv("FG_VALIDA") != NULL,
                                .ppEnabledLayerNames = &layer};
    VK_CHECK(((PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL, "vkCreateInstance"))(&ici, NULL, &I));
#define LI(n) n = (PFN_##n)vkGetInstanceProcAddr(I, #n);
    VK_INSTANCE_FNS(LI)
    VkPhysicalDevice pd[8]; uint32_t np = 8;
    ((PFN_vkEnumeratePhysicalDevices)vkGetInstanceProcAddr(I, "vkEnumeratePhysicalDevices"))(I, &np, pd);
    if (gpu >= np) { printf("GPU %u não existe (%u)\n", gpu, np); return 1; }
    VkPhysicalDevice P = pd[gpu];
    VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(P, &pr); vkGetPhysicalDeviceMemoryProperties(P, &MP);
    VkPhysicalDeviceFeatures have, want = {0}; vkGetPhysicalDeviceFeatures(P, &have);
    want.shaderStorageImageExtendedFormats = have.shaderStorageImageExtendedFormats;
    VkQueueFamilyProperties qf[16]; uint32_t nq = 16, q = 0; vkGetPhysicalDeviceQueueFamilyProperties(P, &nq, qf);
    while (q < nq && !(qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT)) q++;
    const float prio = 1;
    VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = q, .queueCount = 1, .pQueuePriorities = &prio};
    VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi, .pEnabledFeatures = &want};
    VK_CHECK(((PFN_vkCreateDevice)vkGetInstanceProcAddr(I, "vkCreateDevice"))(P, &di, NULL, &D));
#define LD(n) n = (PFN_##n)vkGetDeviceProcAddr(D, #n);
    VK_DEVICE_FNS(LD)
#define L2(v, n) v = (PFN_##n)vkGetDeviceProcAddr(D, #n)
    L2(p_ci, vkCreateImage); L2(p_di, vkDestroyImage); L2(p_ri, vkGetImageMemoryRequirements); L2(p_bi, vkBindImageMemory);
    L2(p_cb, vkCreateBuffer); L2(p_db, vkDestroyBuffer); L2(p_rb, vkGetBufferMemoryRequirements); L2(p_bb, vkBindBufferMemory);
    L2(p_am, vkAllocateMemory); L2(p_fm, vkFreeMemory); L2(p_mm, vkMapMemory);
    VkQueue Q; ((PFN_vkGetDeviceQueue)vkGetDeviceProcAddr(D, "vkGetDeviceQueue"))(D, q, 0, &Q);

    vk2_fg_cfg cfg = {.w = w, .h = h, .flow = (float)atof(ARG(4, "0.5")), .perf = atoi(ARG(5, "1")), .relaxed = atoi(ARG(7, "1")),
                      .r8 = have.shaderStorageImageExtendedFormats, .in_fmt = VK_FORMAT_R8G8B8A8_UNORM,
                      .max_inv = getenv("FG_MAX_INV") ? (uint32_t)atoi(getenv("FG_MAX_INV")) : 0};
    char err[256];
    const uint64_t t0 = (uint64_t)clock();
    vk2_fg_graph *g = vk2_fg_graph_new(P, D, VK_NULL_HANDLE, dll, dn, &cfg, err, sizeof err);
    if (!g) { printf("recusado: %s\n", err); return 1; }
    printf("%s, driver 0x%X, Vulkan %u.%u | %ux%u, fluxo %.2f, %s, %s, R8 %s | preparo %.0f ms, imagens %.1f MB\n", pr.deviceName, pr.driverVersion,
           VK_API_VERSION_MAJOR(pr.apiVersion), VK_API_VERSION_MINOR(pr.apiVersion), w, h, (double)cfg.flow, cfg.perf ? "desempenho" : "qualidade",
           cfg.relaxed ? "16 bits" : "32 bits", cfg.r8 ? "sim" : "não", (double)((uint64_t)clock() - t0) * 1000.0 / CLOCKS_PER_SEC,
           (double)vk2_fg_graph_bytes(g) / 1048576.0);
    vk2_alloc am = {0}; const VkDeviceSize sz = (VkDeviceSize)w * h * 4;
    VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = sz * 2, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkBuffer b = vk2_mem_buffer_create(&bci, 1, "copia", &am);
    VkCommandPool cp; VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = q};
    VK_CHECK(vkCreateCommandPool(D, &pi, NULL, &cp));
    VkCommandBuffer c; VkCommandBufferAllocateInfo cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1};
    VK_CHECK(vkAllocateCommandBuffers(D, &cai, &c));
    VkQueryPool qp; VkQueryPoolCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 3};
    VK_CHECK(vkCreateQueryPool(D, &qci, NULL, &qp));
    uint8_t *prev = malloc(sz), *cur = malloc(sz), *mid = malloc(sz), *avg = malloc(sz);
    double ta[400], tg[400], sg[400], sp[400], sa[400], hg[400];
    uint32_t nt = 0;
    const uint32_t distinct = 14;   /* a cena da CPU é lenta: qualidade em 14 quadros, custo em todos */
    for (uint32_t i = 0; i < frames; i++) {
        const int eval = i >= VK2_FG_HISTORY && i < distinct;
        if (i < distinct) { memcpy(prev, cur, sz); scene(cur, w, h, (float)i); memcpy(am.map, cur, sz); }
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        VK_CHECK(vkBeginCommandBuffer(c, &bi));
        vkCmdResetQueryPool(c, qp, 0, 3);
        vk2_fg_graph_prepare(g, c);
        VkBufferImageCopy r = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {w, h, 1}};
        vkCmdCopyBufferToImage(c, b, vk2_fg_graph_input(g), VK_IMAGE_LAYOUT_GENERAL, 1, &r);
        VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT};
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 0);
        vk2_fg_graph_analyze(g, c);
        vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1);
        vk2_fg_graph_generate(g, c);
        vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 2);
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        r.bufferOffset = sz;
        vkCmdCopyImageToBuffer(c, vk2_fg_graph_output(g, NULL), VK_IMAGE_LAYOUT_GENERAL, b, 1, &r);
        VK_CHECK(vkEndCommandBuffer(c));
        VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c};
        VK_CHECK(vkQueueSubmit(Q, 1, &si, VK_NULL_HANDLE));
        VK_CHECK(vkDeviceWaitIdle(D));
        uint64_t t[3] = {0};
        vkGetQueryPoolResults(D, qp, 0, 3, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        if (i >= VK2_FG_HISTORY) { ta[nt] = (double)(t[1] - t[0]) * (double)pr.limits.timestampPeriod / 1e6; tg[nt++] = (double)(t[2] - t[1]) * (double)pr.limits.timestampPeriod / 1e6; }
        if (!eval) continue;
        const uint32_t e = i - VK2_FG_HISTORY;
        scene(mid, w, h, (float)i - 0.5f);
        for (VkDeviceSize k = 0; k < sz; k++) avg[k] = (uint8_t)((prev[k] + cur[k] + 1) / 2);
        sg[e] = psnr(am.map + sz, mid, w, h, 0); sp[e] = psnr(prev, mid, w, h, 0); sa[e] = psnr(avg, mid, w, h, 0); hg[e] = psnr(am.map + sz, mid, w, h, 1);
        if (ac > 9 && i == distinct - 1) {   /* verdadeiro em cima, gerado embaixo */
            FILE *o = fopen(av[9], "wb");
            if (o) { fprintf(o, "P6 %u %u 255\n", w, h * 2); for (int s = 0; s < 2; s++) for (VkDeviceSize k = 0; k < sz; k += 4) fwrite((s ? am.map + sz : mid) + k, 1, 3, o); fclose(o); }
        }
    }
    const uint32_t ne = distinct - VK2_FG_HISTORY;
    const double a = median(ta, nt), ge = median(tg, nt);
    printf("  GPU (mediana de %u): analise %.2f ms + geracao %.2f ms = %.2f ms por quadro real\n", nt, a, ge, a + ge);
    printf("  PSNR contra o quadro verdadeiro: gerado %.1f dB (HUD parado %.1f) | repetir o anterior %.1f | media dos dois %.1f\n", median(sg, ne), median(hg, ne),
           median(sp, ne), median(sa, ne));
    vk2_fg_graph_free(g);
    return 0;
}
