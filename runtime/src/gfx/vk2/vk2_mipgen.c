/* vk2_mipgen.c - um nível de mip por compute no lugar de um passe de render (ver vk2_mipgen.h). */
#include <stdlib.h>
#include <string.h>

#include "vk2_core.h"
#include "vk2_mipgen_spv.h"
#include "vk2_mipcube_spv.h"
#include "vk2_quad_spv.h"

#define SETS 1024   /* níveis (ou faces) por envio */

static struct {
    int state;                 /* 0 = não criado, 1 = pronto */
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkPipeline pipe[3];        /* 0 = mip 2D, 1 = face de cubo, 2 = os outros quads (vk2_quad.h) */
    struct { VkDescriptorPool pool; uint64_t serial; uint32_t used; } s[VK_SLOTS];
} M;

int vk2_mipgen_on(vk_device *d)
{
    (void)d;
    static int on = -1;
    if (on < 0) {
        on = vk2_profile_get()->mip_compute;   /* RE5VK2_MIPGEN, suporte da GPU e fornecedor: vk2_profile.c */
        RE5_INFO("vk2", "mips do jogo por compute: %s (RE5VK2_MIPGEN=0|1)", on ? "sim" : "não");
    }
    return on;
}

/* RE5VK2_QUAD_COMPUTE (desligado por padrão: tirou fps no A54; =1 liga): ver vk2_quad.h. */
int vk2_quad_on(vk_device *d)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RE5VK2_QUAD_COMPUTE");
        on = !vk2_mipgen_on(d) || vk2_layout_general() || !e || !*e || *e == '0' ? 0 : *e == '2' ? 2 : 1;
        RE5_INFO("vk2", "luminância, reflexo e texturas de efeito por compute: %s (RE5VK2_QUAD_COMPUTE=1 liga, 2 aceita divisa de texel na luminância)",
                 on == 2 ? "sim, modo 2" : on ? "sim" : "não");
    }
    return on;
}

static VkPipeline pipeline(vk_device *d, const uint32_t *code, size_t size)
{
    VkShaderModuleCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
    VkShaderModule mod;
    VkPipeline p;
    VK_CHECK(vkCreateShaderModule(d->dev, &sci, NULL, &mod));
    VkComputePipelineCreateInfo cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                       .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = mod, .pName = "main"},
                                       .layout = M.layout};
    VK_CHECK(vkCreateComputePipelines(d->dev, d->pcache, 1, &cpi, NULL, &p));
    vkDestroyShaderModule(d->dev, mod, NULL);
    return p;
}

static void create(vk_device *d)
{
    VkDescriptorSetLayoutBinding b[3];
    for (uint32_t i = 0; i < 3; i++)   /* 0 e 2 = origens, 1 = destino */
        b[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorType = i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                              .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    VkDescriptorSetLayoutCreateInfo lci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = b};
    VK_CHECK(vkCreateDescriptorSetLayout(d->dev, &lci, NULL, &M.dsl));
    _Static_assert(sizeof(vk2_quad_push) <= sizeof(vk2_cube_push), "push constants");
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(vk2_cube_push)};   /* o maior dos dois; 128 é o mínimo do Vulkan */
    VkPipelineLayoutCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &M.dsl,
                                      .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    VK_CHECK(vkCreatePipelineLayout(d->dev, &pci, NULL, &M.layout));
    M.pipe[0] = pipeline(d, k_mipgen_spv, sizeof k_mipgen_spv);
    M.pipe[1] = pipeline(d, k_mipcube_spv, sizeof k_mipcube_spv);
    M.pipe[2] = pipeline(d, k_quad_spv, sizeof k_quad_spv);
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * SETS}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, SETS}};
    VkDescriptorPoolCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = SETS, .poolSizeCount = 2, .pPoolSizes = ps};
    for (int i = 0; i < VK_SLOTS; i++) VK_CHECK(vkCreateDescriptorPool(d->dev, &dci, NULL, &M.s[i].pool));
    M.state = 1;
}

/* Fora de um passe. src pode ser a própria dst, em outro nível. 0 = não deu (o chamador desenha). */
int vk2_mipgen_run(vk_device *d, vk_image *const src[2], const VkSampler smp[2], vk_image *dst, uint32_t layer, uint32_t level, float lod,
                   int kind, const void *push, const int32_t size[2])
{
    if (!M.state) create(d);
    VkCommandBuffer cb = vk2_cmd(d);
    const int c = d->cur;
    if (M.s[c].serial != d->serial) {   /* slot reaproveitado: a cerca dele já passou */
        VK_CHECK(vkResetDescriptorPool(d->dev, M.s[c].pool, 0));
        M.s[c].serial = d->serial;
        M.s[c].used = 0;
    }
    if (M.s[c].used >= SETS) return 0;
    M.s[c].used++;
    VkDescriptorSet set;
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = M.s[c].pool,
                                      .descriptorSetCount = 1, .pSetLayouts = &M.dsl};
    VK_CHECK(vkAllocateDescriptorSets(d->dev, &ai, &set));
    const size_t sub = (size_t)layer * dst->levels + level;
    VkImageView *sv = &dst->stor_views[sub];
    if (!*sv) {
        VkImageViewUsageCreateInfo vu = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .usage = VK_IMAGE_USAGE_STORAGE_BIT};
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = &vu, .image = dst->image,
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
                                    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, layer, 1}};
        VK_CHECK(vkCreateImageView(d->dev, &vi, NULL, sv));
    }
    const int two = src[1] != NULL;
    /* Os quads leem de outra imagem, que em geral volta a ser alvo ou amostrada por draws: fica no layout de leitura. */
    const VkImageLayout sl = kind == 2 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
    VkDescriptorImageInfo in[3] = {{smp[0], src[0]->view, sl}, {VK_NULL_HANDLE, *sv, VK_IMAGE_LAYOUT_GENERAL},
                                   {smp[two], src[two]->view, sl}};
    VkWriteDescriptorSet w[3];
    for (uint32_t i = 0; i < 3; i++)
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i, .descriptorCount = 1,
                                      .descriptorType = i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                      .pImageInfo = &in[i]};
    vkUpdateDescriptorSets(d->dev, 3, w, 0, NULL);
    /* nível que o compute leu desde a última barreira (o jogo refez a cadeia sem amostrá-la no meio): a gravação espera a leitura */
    if (dst->sub_layouts[sub] == VK_IMAGE_LAYOUT_GENERAL && dst->sub_stages[sub]) dst->sub_dirty[sub] = 1;
    /* tudo em GENERAL, e o que foi escrito (por passe ou compute) visível ao compute */
    int self = 0;
    for (int k = 0; k <= two; k++) {
        if (k && src[1] == src[0]) break;
        self |= src[k] == dst;
        vk2_img_transition(d, cb, src[k], 0, src[k]->levels, 0, src[k]->layers, sl, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }
    if (!self) vk2_img_transition(d, cb, dst, level, 1, layer, 1, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, M.pipe[kind]);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, M.layout, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cb, M.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                       kind == 2 ? sizeof(vk2_quad_push) : kind ? sizeof(vk2_cube_push) : sizeof(vk2_mip_push), push);
    vkCmdDispatch(cb, ((uint32_t)size[0] + 7u) / 8u, ((uint32_t)size[1] + 7u) / 8u, 1);
    vk2_img_mark_written(dst, level, 1, layer, 1);
    dst->sub_stages[sub] = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;   /* quem gravou; e quem leu as origens: */
    for (int k = 0; k <= two; k++) {
        uint32_t lv = (uint32_t)lod < src[k]->levels ? (uint32_t)lod : src[k]->levels - 1u;
        /* em leitura (kind 2) a transição já somou o compute aos estágios que leem */
        for (uint32_t ly = 0; kind != 2 && ly < src[k]->layers; ly++) src[k]->sub_stages[(size_t)ly * src[k]->levels + lv] = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        src[k]->last_use = d->serial;
    }
    d->tm.computes++;
    dst->last_use = d->serial;
    return 1;
}
