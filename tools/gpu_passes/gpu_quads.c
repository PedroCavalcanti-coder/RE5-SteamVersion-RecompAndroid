/* gpu_quads.c - quads do RE5 do vk2_quad.h (luminancia, textura de efeito, reflexo): passe x compute, imagem e tempo. Sem o jogo. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "qvert.h"
#include "qfrag.h"
#include "qcomp.h"
#define REP 32
#define CK(x) do { VkResult r_ = (x); if (r_ < 0) { printf("%s -> %d (linha %d)\n", #x, r_, __LINE__); exit(1); } } while (0)
typedef struct { float t[4][4], texel[2]; int32_t size[2]; float k, lod; int32_t mode; } push;
static VkPhysicalDevice P; static VkDevice D; static VkQueue Q; static VkPhysicalDeviceMemoryProperties MP;
static VkShaderModule mod(const uint32_t *w, size_t n) { VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, n, w}; VkShaderModule m; CK(vkCreateShaderModule(D, &ci, 0, &m)); return m; }
static VkDeviceMemory mem(VkMemoryRequirements r, VkMemoryPropertyFlags f)
{
    uint32_t t = 0;
    while (!(r.memoryTypeBits >> t & 1) || (MP.memoryTypes[t].propertyFlags & f) != f) t++;
    VkMemoryAllocateInfo a = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, r.size, t}; VkDeviceMemory m; CK(vkAllocateMemory(D, &a, 0, &m)); return m;
}
static void bar(VkCommandBuffer c, VkImage i, VkImageLayout a, VkImageLayout b, VkPipelineStageFlags ss, VkAccessFlags sa, VkPipelineStageFlags ds, VkAccessFlags da)
{
    VkImageMemoryBarrier m = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, sa, da, a, b, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, i, {1, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(c, ss, ds, 0, 0, 0, 0, 0, 1, &m);
}
#define GEN VK_IMAGE_LAYOUT_GENERAL
static VkImage image(uint32_t w, uint32_t h, int stor)
{
    static const VkFormat vf[2] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
    VkImageFormatListCreateInfo fl = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, 0, 2, vf};
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, stor ? &fl : 0, stor ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT : 0, VK_IMAGE_TYPE_2D, vf[0], {w, h, 1}, 1, 1, 1, VK_IMAGE_TILING_OPTIMAL,
                            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (stor ? VK_IMAGE_USAGE_STORAGE_BIT : 0)};
    VkImage i; VkMemoryRequirements r; CK(vkCreateImage(D, &ci, 0, &i)); vkGetImageMemoryRequirements(D, i, &r); CK(vkBindImageMemory(D, i, mem(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0)); return i;
}
static VkImageView view(VkImage i, VkFormat f, VkImageUsageFlags u)
{
    VkImageViewUsageCreateInfo vu = {VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, 0, u};
    VkImageViewCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, &vu, 0, i, VK_IMAGE_VIEW_TYPE_2D, f, {0}, {1, 0, 1, 0, 1}}; VkImageView v; CK(vkCreateImageView(D, &ci, 0, &v)); return v;
}
int main(void)
{
    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1}; VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai};
    VkInstance I; CK(vkCreateInstance(&ii, 0, &I)); VkPhysicalDevice pd[8]; uint32_t n = 8; CK(vkEnumeratePhysicalDevices(I, &n, pd)); P = pd[0];
    VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(P, &pp); vkGetPhysicalDeviceMemoryProperties(P, &MP); printf("GPU: %s\n", pp.deviceName);
    float pr = 1; VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr}; const char *ex[] = {"VK_KHR_image_format_list"};
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi, .enabledExtensionCount = 1, .ppEnabledExtensionNames = ex}; CK(vkCreateDevice(P, &di, 0, &D)); vkGetDeviceQueue(D, 0, 0, &Q);
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT}; VkCommandPool cp; CK(vkCreateCommandPool(D, &pi, 0, &cp));
    VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, cp, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; VkCommandBuffer c; CK(vkAllocateCommandBuffers(D, &ca, &c));
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 8u << 20, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT}; VkBuffer b; CK(vkCreateBuffer(D, &bi, 0, &b)); VkMemoryRequirements r; vkGetBufferMemoryRequirements(D, b, &r);
    VkDeviceMemory bm = mem(r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT); CK(vkBindBufferMemory(D, b, bm, 0)); uint8_t *map; CK(vkMapMemory(D, bm, 0, VK_WHOLE_SIZE, 0, (void **)&map));
    VkQueryPoolCreateInfo qp = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 4}; VkQueryPool q; CK(vkCreateQueryPool(D, &qp, 0, &q));
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .addressModeU = 2, .addressModeV = 2, .addressModeW = 2, .maxLod = 1}; VkSampler sm; CK(vkCreateSampler(D, &si, 0, &sm));
    VkDescriptorSetLayoutBinding lb[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT}, {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = lb}; VkDescriptorSetLayout dl; CK(vkCreateDescriptorSetLayout(D, &li, 0, &dl));
    VkPushConstantRange pc = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push)};
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc}; VkPipelineLayout pl; CK(vkCreatePipelineLayout(D, &pli, 0, &pl));
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 32}}; VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 32, .poolSizeCount = 2, .pPoolSizes = ps}; VkDescriptorPool pool; CK(vkCreateDescriptorPool(D, &dp, 0, &pool));
    VkAttachmentDescription at = {0, VK_FORMAT_B8G8R8A8_UNORM, 1, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference ar = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}; VkSubpassDescription sd = {.colorAttachmentCount = 1, .pColorAttachments = &ar}; VkRenderPassCreateInfo ri = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at, .subpassCount = 1, .pSubpasses = &sd}; VkRenderPass rp; CK(vkCreateRenderPass(D, &ri, 0, &rp));
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = mod(k_qvert, sizeof k_qvert), .pName = "main"}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = mod(k_qfrag, sizeof k_qfrag), .pName = "main"}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}; VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1}; VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1}; VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1};
    VkPipelineColorBlendAttachmentState ba = {.colorWriteMask = 15}; VkPipelineColorBlendStateCreateInfo bs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba}; VkDynamicState dy[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR}; VkPipelineDynamicStateCreateInfo dd = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dy};
    VkGraphicsPipelineCreateInfo gi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &bs, .pDynamicState = &dd, .layout = pl, .renderPass = rp}; VkPipeline gp, kp; CK(vkCreateGraphicsPipelines(D, 0, 1, &gi, 0, &gp));
    VkComputePipelineCreateInfo ki = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = mod(k_qcomp, sizeof k_qcomp), .pName = "main"}, .layout = pl}; CK(vkCreateComputePipelines(D, 0, 1, &ki, 0, &kp));
    static const struct { const char *nm; int mode; uint32_t sw, sh, w, h; } T[] = {{"luminancia da cena", 3, 640, 360, 160, 90}, {"copia", 0, 160, 90, 64, 64}, {"media 4x4", 2, 64, 64, 16, 16}, {"media 4x4", 2, 16, 16, 4, 4}, {"relevo de efeito", 1, 256, 256, 256, 256}, {"reducao do reflexo", 4, 128, 128, 64, 64}, {"reducao do reflexo", 4, 16, 16, 8, 8}};
    double tp = 0, tc = 0;
    for (size_t k = 0; k < sizeof T / sizeof T[0]; k++) {
        const uint32_t w = T[k].w, h = T[k].h; VkImage src = image(T[k].sw, T[k].sh, 0), dst[2] = {image(w, h, 0), image(w, h, 1)};
        VkImageView sv = view(src, VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT), rv = view(dst[0], VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT), ov = view(dst[1], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT);
        VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 1, .pAttachments = &rv, .width = w, .height = h, .layers = 1}; VkFramebuffer fb; CK(vkCreateFramebuffer(D, &fi, 0, &fb));
        VkDescriptorSetAllocateInfo sa = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, pool, 1, &dl}; VkDescriptorSet set; CK(vkAllocateDescriptorSets(D, &sa, &set)); VkDescriptorImageInfo in = {sm, sv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, on = {0, ov, GEN};
        VkWriteDescriptorSet wd[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &in}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &on}}; vkUpdateDescriptorSets(D, 2, wd, 0, 0);
        for (uint32_t i = 0, s = 1; i < T[k].sw * T[k].sh * 4; i++) { s = s * 1664525u + 1013904223u; map[i] = (uint8_t)(s >> 24); }
        push p = {.size = {(int32_t)w, (int32_t)h}, .k = 2, .mode = T[k].mode, .lod = T[k].sw > w ? 1.0f : 0.0f}; if (p.mode == 2) p.texel[0] = 1.0f / (float)w, p.texel[1] = 1.0f / (float)h;
        for (int a = 0; a < 4; a++) { const float ox = (a & 1 ? .5f : p.mode == 4 ? -.5f : 0) / (float)T[k].sw, oy = (a & 2 ? .5f : p.mode == 4 ? -.5f : 0) / (float)T[k].sh; p.t[a][0] = .5f / (float)w + ox; p.t[a][1] = 1.0f / (float)w; p.t[a][2] = .5f / (float)h + oy; p.t[a][3] = 1.0f / (float)h; }
        double best[2] = {1e30, 1e30};
        for (int it = 0; it < 12; it++) {
            VkCommandBufferBeginInfo cb = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; CK(vkBeginCommandBuffer(c, &cb)); vkCmdResetQueryPool(c, q, 0, 4); VkBufferImageCopy cc = {.imageSubresource = {1, 0, 0, 1}, .imageExtent = {T[k].sw, T[k].sh, 1}};
            if (!it) { bar(c, src, 0, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT); vkCmdCopyBufferToImage(c, b, src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cc); bar(c, src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT); }
            bar(c, dst[0], 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 1, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT); bar(c, dst[1], 0, GEN, 1, 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
            vkCmdPushConstants(c, pl, pc.stageFlags, 0, sizeof p, &p); vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, 0);
            for (int x = 0; x < REP; x++) {   /* como na cadeia do jogo: cada um espera o anterior */
                bar(c, dst[0], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
                VkRenderPassBeginInfo rb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp, fb, {{0, 0}, {w, h}}}; vkCmdBeginRenderPass(c, &rb, 0); vkCmdBindPipeline(c, 0, gp); VkViewport v = {0, 0, (float)w, (float)h, 0, 1}; VkRect2D sc = {{0, 0}, {w, h}}; vkCmdSetViewport(c, 0, 1, &v); vkCmdSetScissor(c, 0, 1, &sc); vkCmdBindDescriptorSets(c, 0, pl, 0, 1, &set, 0, 0); vkCmdDraw(c, 4, 1, 0, 0); vkCmdEndRenderPass(c);
            }
            vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, 1); vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, kp); vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, 0); vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, 2);
            for (int x = 0; x < REP; x++) { bar(c, dst[1], GEN, GEN, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT); vkCmdDispatch(c, (w + 7) / 8, (h + 7) / 8, 1); }
            vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q, 3);
            bar(c, dst[0], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, GEN, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT); bar(c, dst[1], GEN, GEN, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            for (int a = 0; a < 2; a++) { VkBufferImageCopy o = {.bufferOffset = (4u + (uint32_t)a * 2u) << 20, .imageSubresource = {1, 0, 0, 1}, .imageExtent = {w, h, 1}}; vkCmdCopyImageToBuffer(c, dst[a], GEN, b, 1, &o); }
            CK(vkEndCommandBuffer(c)); VkSubmitInfo su = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c}; CK(vkQueueSubmit(Q, 1, &su, 0)); CK(vkQueueWaitIdle(Q));
            uint64_t ts[4]; CK(vkGetQueryPoolResults(D, q, 0, 4, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
            for (int a = 0; a < 2; a++) { const double us = (double)(ts[2 * a + 1] - ts[2 * a]) * pp.limits.timestampPeriod / 1000.0 / REP; if (us < best[a]) best[a] = us; }
        }
        uint32_t nd = 0, mx = 0; for (uint32_t i = 0; i < w * h * 4; i++) { const int d = abs(map[(4u << 20) + i] - map[(6u << 20) + i]); nd += d != 0; if ((uint32_t)d > mx) mx = (uint32_t)d; }
        printf("%-20s %3ux%-3u -> %3ux%-3u  passe %7.1f us  compute %7.1f us | %u de %u canais diferentes (max %u)\n", T[k].nm, T[k].sw, T[k].sh, w, h, best[0], best[1], nd, w * h * 4, mx);
        const double m = k < 4 ? 2 : k == 4 ? 4 : 0; tp += m * best[0]; tc += m * best[1];   /* parte 3: 2 cadeias de luminancia e 4 texturas de efeito por quadro */
    }
    printf("por quadro da parte 3 (2 cadeias de luminancia + 4 texturas de efeito): passes %.2f ms, compute %.2f ms\n", tp / 1000, tc / 1000);
    return 0;
}
