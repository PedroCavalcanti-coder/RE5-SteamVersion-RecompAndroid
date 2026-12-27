/*
 * gpu_passes.c - quanto custa, nesta GPU, uma cadeia de mips feita passe a passe (como o RE5 pede) e de outros jeitos.
 * Sem o jogo: cria um device Vulkan, repete N cadeias de 128x128 a 1x1 num envio só e mede com timestamps.
 * Uso no aparelho: ./gpu_passes [cadeias por envio]. Compilar: tools/gpu_passes/rodar.sh (Mali) ou rodar_adreno.sh.
 *
 * Os modos "limpo" usam alvos sem MUTABLE_FORMAT nem STORAGE, que é como o perfil Adreno do vk2 cria (vk2_profile.c): na
 * Adreno esses dois podem desligar o UBWC. A segunda tabela põe um passe de cena 1280x720 entre as cadeias, porque o custo de
 * alternar desenho e compute não aparece numa fila só de mips.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vulkan.h>

#include "vert.h"
#include "frag.h"
#include "comp.h"
#include "mip.h"
#include "ref.h"

#define LV 8
#define MAXC 32
#define CK(x) do { VkResult r_ = (x); if (r_ < 0) { printf("%s -> %d (linha %d)\n", #x, r_, __LINE__); exit(1); } } while (0)
enum { M_LOAD, M_DONTCARE, M_VSBAR, M_RPDEP, M_COMPUTE, M_BLIT, M_PARALLEL, M_GENERAL, M_GENERAL_FS, M_MIPGEN, M_CLEAN_LOAD, M_CLEAN_DC, M_CLEAN_BLIT, M_SCENE, M_N };
static const char *const NAME[M_N] = {"passe LOAD (como hoje)", "passe DONT_CARE", "passe LOAD, barreira ate VERTEX", "passe LOAD + dep. do passe", "compute por nivel", "blit por nivel", "passes, cadeias intercaladas", "vk2 antes: GENERAL, espera tudo", "vk2 novo: GENERAL, so fragmento", "vk2 novo: mipgen por compute", "limpo: passe LOAD", "limpo: passe DONT_CARE (Adreno)", "limpo: blit por nivel", "so a cena"};

static VkPhysicalDevice P; static VkDevice D; static VkQueue Q; static uint32_t qf; static VkPhysicalDeviceMemoryProperties MP;
/* [k + MAXC]: a mesma cadeia em imagem limpa */
static VkImage img[2 * MAXC]; static VkImageView lv[2 * MAXC][LV], sv[2 * MAXC][LV], all[2 * MAXC]; static VkRenderPass rp[4]; static VkFramebuffer fb[2 * MAXC][LV];
static VkDescriptorSetLayout dsl; static VkPipelineLayout pl; static VkPipeline gp, cp, mp, fp; static VkDescriptorSet ds[2 * MAXC][LV], dg[2 * MAXC][LV]; static VkPipelineLayout pl2;
typedef struct { float uv[4]; int32_t size[2]; float lod, scale; int32_t mode; } push;

static int g_mode;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static long rd1(const char *p) { FILE *f = fopen(p, "r"); long v = -1; if (f) { if (fscanf(f, "%ld", &v) != 1) v = -1; fclose(f); } return v; }
/* MHz da GPU: Exynos (kHz) ou Adreno (kgsl, Hz); -1 sem leitura */
static long mhz(void) { long v = rd1("/sys/kernel/gpu/gpu_clock"); if (v > 0) return v / 1000; v = rd1("/sys/class/kgsl/kgsl-3d0/gpuclk"); return v > 0 ? v / 1000000 : -1; }

static void bar(VkCommandBuffer c, VkImage i, uint32_t l, VkImageLayout a, VkImageLayout b, VkPipelineStageFlags ss, VkAccessFlags sa, VkPipelineStageFlags ds_, VkAccessFlags da)
{
    VkImageMemoryBarrier m = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, sa, da, a, b, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, i, {VK_IMAGE_ASPECT_COLOR_BIT, l, 1, 0, 1}};
    vkCmdPipelineBarrier(c, ss, ds_, 0, 0, 0, 0, 0, 1, &m);
}

static VkShaderModule mod(const uint32_t *w, size_t n)
{
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, n, w}; VkShaderModule m; CK(vkCreateShaderModule(D, &ci, 0, &m)); return m;
}

static void one(VkCommandBuffer c, int m, int k, int l)
{
    const VkImageLayout RO = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, CO = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, GE = VK_IMAGE_LAYOUT_GENERAL, TS = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, TD = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    const VkPipelineStageFlags FS = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, CS = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, CA = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, TR = VK_PIPELINE_STAGE_TRANSFER_BIT;
    uint32_t w = 128u >> l; if (!w) w = 1;
    if (m >= M_CLEAN_LOAD) { k += MAXC; m = m == M_CLEAN_LOAD ? M_LOAD : m == M_CLEAN_DC ? M_DONTCARE : M_BLIT; }
    if (m >= M_GENERAL) {   /* a imagem toda em GENERAL, lida pela vista de todos os niveis com o LOD explicito */
        push pc = {{0.5f / w, 1.0f / w, 0.5f / w, 1.0f / w}, {(int)w, (int)w}, (float)(l - 1), 1.3f, g_mode};
        const VkPipelineStageFlags VS = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, ALLG = VS | FS | CA | TR | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        if (m == M_MIPGEN) {
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, mp); vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl2, 0, 1, &dg[k][l], 0, 0);
            vkCmdPushConstants(c, pl2, VK_SHADER_STAGE_ALL, 0, sizeof pc, &pc); vkCmdDispatch(c, (w + 7) / 8, (w + 7) / 8, 1);
            bar(c, img[k], l, GE, GE, CS, VK_ACCESS_SHADER_WRITE_BIT, CS | FS, VK_ACCESS_SHADER_READ_BIT);
            return;
        }
        VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp[3], fb[k][l], {{0, 0}, {w, w}}, 0, 0};
        vkCmdBeginRenderPass(c, &bi, VK_SUBPASS_CONTENTS_INLINE); vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, fp);
        VkViewport v = {0, 0, w, w, 0, 1}; VkRect2D s = {{0, 0}, {w, w}}; vkCmdSetViewport(c, 0, 1, &v); vkCmdSetScissor(c, 0, 1, &s); vkCmdPushConstants(c, pl2, VK_SHADER_STAGE_ALL, 0, sizeof pc, &pc);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl2, 0, 1, &dg[k][l], 0, 0); vkCmdDraw(c, 4, 1, 0, 0); vkCmdEndRenderPass(c);
        if (m == M_GENERAL) bar(c, img[k], l, GE, GE, ALLG, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, ALLG, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        else bar(c, img[k], l, GE, GE, CA, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, FS, VK_ACCESS_SHADER_READ_BIT);
        return;
    }
    if (m == M_COMPUTE) {
        bar(c, img[k], l, VK_IMAGE_LAYOUT_UNDEFINED, GE, CS, 0, CS, VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, cp); vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds[k][l], 0, 0);
        vkCmdDispatch(c, (w + 7) / 8, (w + 7) / 8, 1);
        bar(c, img[k], l, GE, RO, CS, VK_ACCESS_SHADER_WRITE_BIT, CS | FS, VK_ACCESS_SHADER_READ_BIT);
    } else if (m == M_BLIT) {
        uint32_t s = w * 2; if (w == 1 && l > 7) s = 1;
        bar(c, img[k], l, VK_IMAGE_LAYOUT_UNDEFINED, TD, TR, 0, TR, VK_ACCESS_TRANSFER_WRITE_BIT);
        bar(c, img[k], l - 1, RO, TS, TR | FS, 0, TR, VK_ACCESS_TRANSFER_READ_BIT);
        VkImageBlit b = {{VK_IMAGE_ASPECT_COLOR_BIT, l - 1, 0, 1}, {{0, 0, 0}, {s, s, 1}}, {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {{0, 0, 0}, {w, w, 1}}};
        vkCmdBlitImage(c, img[k], TS, img[k], TD, 1, &b, VK_FILTER_LINEAR);
        bar(c, img[k], l, TD, RO, TR, VK_ACCESS_TRANSFER_WRITE_BIT, TR | FS, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT);
    } else {
        bar(c, img[k], l, RO, CO, FS, 0, CA, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp[m == M_DONTCARE ? 1 : m == M_RPDEP ? 2 : 0], fb[k][l], {{0, 0}, {w, w}}, 0, 0};
        vkCmdBeginRenderPass(c, &bi, VK_SUBPASS_CONTENTS_INLINE); vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
        VkViewport v = {0, 0, w, w, 0, 1}; VkRect2D s = {{0, 0}, {w, w}}; vkCmdSetViewport(c, 0, 1, &v); vkCmdSetScissor(c, 0, 1, &s);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds[k][l], 0, 0); vkCmdDraw(c, 4, 1, 0, 0); vkCmdEndRenderPass(c);
        bar(c, img[k], l, CO, RO, CA, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, FS | (m == M_VSBAR ? VK_PIPELINE_STAGE_VERTEX_SHADER_BIT : 0), VK_ACCESS_SHADER_READ_BIT);
    }
}

int main(int argc, char **argv)
{
    int chains = argc > 1 ? atoi(argv[1]) : 12; if (chains < 1 || chains > MAXC) chains = 12;
    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1}; VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai}; VkInstance I; CK(vkCreateInstance(&ii, 0, &I));
    uint32_t n = 1; vkEnumeratePhysicalDevices(I, &n, &P); VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(P, &pp); vkGetPhysicalDeviceMemoryProperties(P, &MP);
    VkQueueFamilyProperties qp[8]; n = 8; vkGetPhysicalDeviceQueueFamilyProperties(P, &n, qp); for (qf = 0; qf < n; qf++) if ((qp[qf].queueFlags & 3) == 3) break;
    float pr = 1; VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &pr}; VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi}; CK(vkCreateDevice(P, &di, 0, &D)); vkGetDeviceQueue(D, qf, 0, &Q);
    printf("%s driver %u.%u.%u, %d cadeias de 8 niveis por envio\n", pp.deviceName, pp.driverVersion >> 22, pp.driverVersion >> 12 & 1023, pp.driverVersion & 4095, chains);
    {   /* o que o vk2 decide pelos recursos da GPU (vk2_profile.c, vertex_format_dev): serve de log para relato de jogador */
        VkPhysicalDeviceDriverProperties dr = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES}; VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &dr}; vkGetPhysicalDeviceProperties2(P, &p2);
        VkPhysicalDeviceFeatures ft; vkGetPhysicalDeviceFeatures(P, &ft);
        printf("fornecedor 0x%X, driver %s %s (id %d), textureCompressionBC %d, robustBufferAccess %d, maxUniformBufferRange %u\n", pp.vendorID, dr.driverName, dr.driverInfo, (int)dr.driverID, ft.textureCompressionBC, ft.robustBufferAccess, pp.limits.maxUniformBufferRange);
        static const struct { VkFormat f; const char *n; int vertex; VkFormatFeatureFlags bit; } q[] = {
            {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, "BC1 textura", 0, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT}, {VK_FORMAT_BC2_UNORM_BLOCK, "BC2 textura", 0, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT}, {VK_FORMAT_BC3_UNORM_BLOCK, "BC3 textura", 0, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT}, {VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, "ETC2 RGBA8 textura", 0, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT},
            {VK_FORMAT_R8G8B8A8_USCALED, "UBYTE4 USCALED vertice", 1, VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT}, {VK_FORMAT_R8G8B8A8_UINT, "UBYTE4 UINT vertice", 1, VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT}, {VK_FORMAT_R16G16B16A16_SNORM, "SHORT4N vertice", 1, VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT}, {VK_FORMAT_D24_UNORM_S8_UINT, "D24S8", 0, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT},
            {VK_FORMAT_R8G8B8A8_UNORM, "RGBA8 gravavel", 0, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT}, {VK_FORMAT_B8G8R8A8_UNORM, "BGRA8 gravavel", 0, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT}, {VK_FORMAT_R32G32B32A32_SFLOAT, "RGBA32F filtro linear", 0, VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT}};
        for (size_t i = 0; i < sizeof q / sizeof *q; i++) { VkFormatProperties x; vkGetPhysicalDeviceFormatProperties(P, q[i].f, &x); printf("  %-24s %s\n", q[i].n, (q[i].vertex ? x.bufferFeatures : x.optimalTilingFeatures) & q[i].bit ? "sim" : "nao"); }
    }
    const VkFormat F = VK_FORMAT_B8G8R8A8_UNORM, SF = VK_FORMAT_R8G8B8A8_UNORM;
    for (int k = 0; k < 4; k++) {
        const VkImageLayout AL = k == 3 ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentDescription a = {0, F, 1, k == 1 ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, 2, 1, AL, AL};
        VkAttachmentReference r = {0, AL}; VkSubpassDescription s = {.colorAttachmentCount = 1, .pColorAttachments = &r};
        const VkPipelineStageFlags X = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        VkSubpassDependency dep[2] = {{VK_SUBPASS_EXTERNAL, 0, X, X, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT, 0}, {0, VK_SUBPASS_EXTERNAL, X, X, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0}};
        /* sem dependencia explicita a implicita vale; as duas de cima existem no modo RPDEP */
        VkRenderPassCreateInfo ci = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &a, 1, &s, k == 2 ? 2 : 0, k == 2 ? dep : 0}; CK(vkCreateRenderPass(D, &ci, 0, &rp[k]));
    }
    VkSamplerCreateInfo sc = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = 1, .minFilter = 1, .mipmapMode = 0, .addressModeU = 2, .addressModeV = 2, .addressModeW = 2, .maxLod = 1000}; VkSampler sm; CK(vkCreateSampler(D, &sc, 0, &sm));
    VkDescriptorSetLayoutBinding b[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_ALL, 0}, {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0}};
    VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = b}; CK(vkCreateDescriptorSetLayout(D, &dl, 0, &dsl));
    VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl}; CK(vkCreatePipelineLayout(D, &pi, 0, &pl)); VkPushConstantRange pr2 = {VK_SHADER_STAGE_ALL, 0, sizeof(push)}; pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &pr2; CK(vkCreatePipelineLayout(D, &pi, 0, &pl2));
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * MAXC * LV}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4 * MAXC * LV}}; VkDescriptorPoolCreateInfo pc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 4 * MAXC * LV, .poolSizeCount = 2, .pPoolSizes = ps}; VkDescriptorPool dp; CK(vkCreateDescriptorPool(D, &pc, 0, &dp));
    for (int kk = 0; kk < 2 * chains; kk++) {
        const int clean = kk >= chains, k = clean ? kk - chains + MAXC : kk;
        VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT, .imageType = VK_IMAGE_TYPE_2D, .format = F, .extent = {128, 128, 1}, .mipLevels = LV, .arrayLayers = 1, .samples = 1, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT}; if (clean) { ic.flags = 0; ic.usage &= ~VK_IMAGE_USAGE_STORAGE_BIT; } CK(vkCreateImage(D, &ic, 0, &img[k]));
        VkMemoryRequirements mr; vkGetImageMemoryRequirements(D, img[k], &mr); uint32_t t = 0; while (!(mr.memoryTypeBits >> t & 1)) t++;
        VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size, t}; VkDeviceMemory mem; CK(vkAllocateMemory(D, &ma, 0, &mem)); CK(vkBindImageMemory(D, img[k], mem, 0));
        for (int l = 0; l < LV; l++) {
            VkImageViewUsageCreateInfo vu = {VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, 0, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
            VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = &vu, .image = img[k], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = F, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, l, 1, 0, 1}}; CK(vkCreateImageView(D, &vc, 0, &lv[k][l])); vc.format = SF; vu.usage = VK_IMAGE_USAGE_STORAGE_BIT; if (!clean) CK(vkCreateImageView(D, &vc, 0, &sv[k][l]));
            VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp[0], .attachmentCount = 1, .pAttachments = &lv[k][l], .width = 128u >> l, .height = 128u >> l, .layers = 1}; CK(vkCreateFramebuffer(D, &fc, 0, &fb[k][l]));
            VkDescriptorSetAllocateInfo da = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, dp, 1, &dsl}; CK(vkAllocateDescriptorSets(D, &da, &ds[k][l]));
            VkDescriptorImageInfo a0 = {sm, lv[k][l ? l - 1 : 0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, a1 = {0, sv[k][l], VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, ds[k][l], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &a0}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, ds[k][l], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &a1}}; vkUpdateDescriptorSets(D, clean ? 1 : 2, w, 0, 0);
            if (!l) { VkImageViewCreateInfo ac = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = &vu, .image = img[k], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = F, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, LV, 0, 1}}; vu.usage = VK_IMAGE_USAGE_SAMPLED_BIT; CK(vkCreateImageView(D, &ac, 0, &all[k])); }
            CK(vkAllocateDescriptorSets(D, &da, &dg[k][l])); w[0].dstSet = w[1].dstSet = dg[k][l]; a0.imageView = all[k]; a0.imageLayout = VK_IMAGE_LAYOUT_GENERAL; vkUpdateDescriptorSets(D, clean ? 1 : 2, w, 0, 0);
        }
    }
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, mod(k_vert, sizeof k_vert), "main"}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, mod(k_frag, sizeof k_frag), "main"}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}; VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
    VkPipelineViewportStateCreateInfo vs = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1}; VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1}; VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1};
    VkPipelineColorBlendAttachmentState ba = {.colorWriteMask = 15}; VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba}; VkDynamicState dy[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR}; VkPipelineDynamicStateCreateInfo dc = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dy};
    VkGraphicsPipelineCreateInfo gi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vs, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .pDynamicState = &dc, .layout = pl, .renderPass = rp[0]}; CK(vkCreateGraphicsPipelines(D, 0, 1, &gi, 0, &gp)); st[1].module = mod(k_ref, sizeof k_ref); gi.layout = pl2; CK(vkCreateGraphicsPipelines(D, 0, 1, &gi, 0, &fp));
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod(k_comp, sizeof k_comp), "main"}, .layout = pl}; CK(vkCreateComputePipelines(D, 0, 1, &ci, 0, &cp)); ci.stage.module = mod(k_mip, sizeof k_mip); ci.layout = pl2; CK(vkCreateComputePipelines(D, 0, 1, &ci, 0, &mp));
    VkCommandPoolCreateInfo cpi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, qf}; VkCommandPool cmp; CK(vkCreateCommandPool(D, &cpi, 0, &cmp)); VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, cmp, 0, 1}; VkCommandBuffer c; CK(vkAllocateCommandBuffers(D, &ca, &c));
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence f; CK(vkCreateFence(D, &fi, 0, &f)); VkQueryPoolCreateInfo qc = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2}; VkQueryPool qpool; CK(vkCreateQueryPool(D, &qc, 0, &qpool));
    {   /* mesma entrada (ruido), nivel a nivel: desenho do jogo x compute. Conta os pontos diferentes. */
        const uint32_t BS = 128 * 128 * 4 * 2; VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = BS, .usage = 3}; VkBuffer buf; CK(vkCreateBuffer(D, &bc, 0, &buf)); VkMemoryRequirements mr; vkGetBufferMemoryRequirements(D, buf, &mr);
        uint32_t t = 0; while (!(mr.memoryTypeBits >> t & 1) || (MP.memoryTypes[t].propertyFlags & 6) != 6) t++; VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size, t}; VkDeviceMemory mem; CK(vkAllocateMemory(D, &ma, 0, &mem)); CK(vkBindBufferMemory(D, buf, mem, 0)); uint8_t *p; CK(vkMapMemory(D, mem, 0, BS, 0, (void **)&p));
        static uint8_t out[2][128 * 128 * 4 * 2];
        for (g_mode = 0; g_mode < 2; g_mode++) {
            for (int way = 0; way < 2; way++) {
                uint32_t sd = 99; for (uint32_t i = 0; i < 128 * 128 * 4; i++) { sd = sd * 1664525u + 1013904223u; p[i] = (uint8_t)(sd >> 24); }
                VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = 1}; CK(vkBeginCommandBuffer(c, &bi)); const VkPipelineStageFlags A = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; const VkAccessFlags RW = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
                for (int l = 0; l < LV; l++) bar(c, img[0], l, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, A, 0, A, RW);
                VkBufferImageCopy r0 = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {128, 128, 1}}; vkCmdCopyBufferToImage(c, buf, img[0], VK_IMAGE_LAYOUT_GENERAL, 1, &r0); bar(c, img[0], 0, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, A, RW, A, RW);
                for (int l = 1; l < LV; l++) { one(c, way ? M_MIPGEN : M_GENERAL, 0, l); bar(c, img[0], l, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, A, RW, A, RW); }
                uint32_t off = 0; for (int l = 1; l < LV; l++) { uint32_t w = 128u >> l; VkBufferImageCopy r1 = {off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {0, 0, 0}, {w, w, 1}}; vkCmdCopyImageToBuffer(c, img[0], VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r1); off += w * w * 4; }
                CK(vkEndCommandBuffer(c)); VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c}; CK(vkQueueSubmit(Q, 1, &si, f)); CK(vkWaitForFences(D, 1, &f, 1, ~0ull)); vkResetFences(D, 1, &f); memcpy(out[way], p, off);
            }
            uint32_t dif = 0, mx = 0, tn = 0, uniq = 0; for (int l = 1; l < LV; l++) tn += (128u >> l) * (128u >> l) * 4;
            for (uint32_t i = 0; i < tn; i++) { int e = abs(out[0][i] - out[1][i]); dif += e != 0; if ((uint32_t)e > mx) mx = e; uniq += i && out[0][i] != out[0][i - 1]; }
            printf("igualdade modo %d: %u de %u canais diferentes, maior diferenca %u/255 (variacao na referencia: %u)\n", g_mode, dif, tn, mx, uniq);
        }
        g_mode = 1;
    }
    /* alvo de cena 1280x720 para a segunda tabela */
    const uint32_t SW = 1280, SH = 720; VkImage sci; VkImageView scv; VkFramebuffer scf;
    {
        VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = F, .extent = {SW, SH, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT}; CK(vkCreateImage(D, &ic, 0, &sci));
        VkMemoryRequirements mr; vkGetImageMemoryRequirements(D, sci, &mr); uint32_t t = 0; while (!(mr.memoryTypeBits >> t & 1)) t++;
        VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size, t}; VkDeviceMemory mem; CK(vkAllocateMemory(D, &ma, 0, &mem)); CK(vkBindImageMemory(D, sci, mem, 0));
        VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = sci, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = F, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}}; CK(vkCreateImageView(D, &vc, 0, &scv));
        VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp[0], .attachmentCount = 1, .pAttachments = &scv, .width = SW, .height = SH, .layers = 1}; CK(vkCreateFramebuffer(D, &fc, 0, &scf));
    }
    const int R = 60, B = 3;
    for (int scene = 0; scene < 2; scene++) {
    double tot[M_N] = {0}, wall[M_N] = {0}; long clk[M_N] = {0};
    printf(scene ? "\ncom um passe de cena 1280x720 entre as cadeias (a linha 'so a cena' e a base):\n" : "\nso as cadeias:\n");
    for (int bl = 0; bl < B; bl++) for (int m = 0; m < M_N; m++) for (int r = -8; r < R && m != (scene ? M_PARALLEL : M_SCENE); r++) {   /* blocos alternados; 8 de aquecimento */
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = 1}; CK(vkBeginCommandBuffer(c, &bi)); vkCmdResetQueryPool(c, qpool, 0, 2);
        for (int k = 0; k < chains; k++) for (int l = 0; l < LV; l++) bar(c, img[m >= M_CLEAN_LOAD ? k + MAXC : k], l, VK_IMAGE_LAYOUT_UNDEFINED, m >= M_GENERAL && m < M_CLEAN_LOAD ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT);
        vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qpool, 0);
        if (m == M_PARALLEL) { for (int l = 1; l < LV; l++) for (int k = 0; k < chains; k++) one(c, M_LOAD, k, l); }
        else for (int k = 0; k < chains; k++) {
            if (scene) {   /* le o ultimo nivel da cadeia anterior, como o jogo le o reflexo */
                const int clean = m >= M_CLEAN_LOAD, gen = m >= M_GENERAL && !clean, q = (k ? k - 1 : 0) + (clean ? MAXC : 0);
                if (m == M_BLIT || m == M_CLEAN_BLIT) for (int l = 0; k && l < LV - 1; l++) bar(c, img[q], l, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
                bar(c, sci, 0, k ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, k ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
                VkRenderPassBeginInfo sb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp[0], scf, {{0, 0}, {SW, SH}}, 0, 0}; vkCmdBeginRenderPass(c, &sb, VK_SUBPASS_CONTENTS_INLINE);
                VkViewport v = {0, 0, SW, SH, 0, 1}; VkRect2D s = {{0, 0}, {SW, SH}}; vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, gen ? fp : gp); vkCmdSetViewport(c, 0, 1, &v); vkCmdSetScissor(c, 0, 1, &s);
                push pc = {{0}, {1, 1}, 0, 1, 0}; if (gen) vkCmdPushConstants(c, pl2, VK_SHADER_STAGE_ALL, 0, sizeof pc, &pc);
                vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, gen ? pl2 : pl, 0, 1, gen ? &dg[q][LV - 1] : &ds[q][LV - 1], 0, 0);
                for (int i = 0; i < 2; i++) vkCmdDraw(c, 4, 1, 0, 0); vkCmdEndRenderPass(c);
                if (m == M_SCENE) continue;
            }
            for (int l = 1; l < LV; l++) one(c, m, k, l);
        }
        vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qpool, 1); CK(vkEndCommandBuffer(c));
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c}; double t0 = now(); CK(vkQueueSubmit(Q, 1, &si, f)); CK(vkWaitForFences(D, 1, &f, 1, ~0ull)); double t1 = now(); vkResetFences(D, 1, &f);
        uint64_t q[2]; CK(vkGetQueryPoolResults(D, qpool, 0, 2, sizeof q, q, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        if (r >= 0) { tot[m] += (q[1] - q[0]) * (double)pp.limits.timestampPeriod * 1e-6; wall[m] += t1 - t0; if (r % 10 == 0) clk[m] += mhz(); }
    }
    const int L = chains * (LV - 1);
    for (int m = 0; m < M_N; m++) if (m != (scene ? M_PARALLEL : M_SCENE)) printf("%-34s GPU %7.2f ms  parede %7.2f ms  %6.1f us por etapa  (GPU a ~%ld MHz)\n", NAME[m], tot[m] / (R * B), wall[m] / (R * B), tot[m] / (R * B) / L * 1000, clk[m] / (R / 10 * B));
    }
    return 0;
}
