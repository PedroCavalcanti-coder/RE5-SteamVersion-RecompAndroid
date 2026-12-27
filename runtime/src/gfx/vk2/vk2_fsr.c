/* vk2_fsr.c - FSR 1.0 no Present do vk2 (ver vk2_fsr.h). Pipelines, imagem intermediária e a gravação dos passes. */
#include "vk2_fsr.h"

#include "vk2_blit_spv.h"
#include "vk2_fsr_spv.h"

/* Estado do FSR; dono: d->fsr (alocado na primeira swapchain com o FSR ligado). */
#define FSR_SETS (2 * VK_SLOTS)   /* por envio: o quadro real e, com a geração de quadros, o gerado */
struct vk2_fsr {
    int ok;                          /* pipelines prontas para f->fmt */
    VkFormat fmt;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkDescriptorPool pool;
    VkDescriptorSet set_bb[FSR_SETS];    /* um por envio: só se atualiza o que a GPU já terminou */
    VkDescriptorSet set_mid[FSR_SETS];
    VkImageView bb_view[FSR_SETS];       /* o que cada set_bb aponta */
    VkImageLayout bb_layout[FSR_SETS];
    VkImageView mid_view_set[FSR_SETS];  /* o que cada set_mid aponta */
    VkPipeline easu, rcas;
    VkImage mid;                     /* saída do EASU quando há RCAS: do tamanho do retângulo de destino */
    vk2_alloc mid_mem;
    VkImageView mid_view;
    uint32_t mid_w, mid_h;
    PFN_vkCmdPushConstants push;
    uint32_t log_key[4];             /* bb e retângulo do último log */
};

int vk2_fsr_requested(void) { return vk2_fsr_options()->enabled; }

static void make_pipe(vk_device *d, vk2_fsr *f, const uint32_t *fs, size_t fs_size, VkPipeline *out)
{
    VkShaderModuleCreateInfo vsi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof k_blit_vs_spv,
                                    .pCode = k_blit_vs_spv};
    VkShaderModuleCreateInfo fsi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = fs_size, .pCode = fs};
    VkShaderModule vs, ps;
    VK_CHECK(vkCreateShaderModule(d->dev, &vsi, NULL, &vs));
    VK_CHECK(vkCreateShaderModule(d->dev, &fsi, NULL, &ps));
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = ps, .pName = "main"},
    };
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1,
                                            .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                 .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState cba = {.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
    VkPipelineColorBlendStateCreateInfo bs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = 1, .pAttachments = &cba};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                           .dynamicStateCount = 2, .pDynamicStates = dyn};
    VkFormat sf[4] = {f->fmt, VK_FORMAT_UNDEFINED, VK_FORMAT_UNDEFINED, VK_FORMAT_UNDEFINED};
    VkGraphicsPipelineCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .renderPass = vk2_compat_pass(1, sf, VK_FORMAT_UNDEFINED, 0),
        .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp,
        .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &bs, .pDynamicState = &dy,
        .layout = f->layout,
    };
    VK_CHECK(vkCreateGraphicsPipelines(d->dev, d->pcache, 1, &ci, NULL, out));
    vkDestroyShaderModule(d->dev, vs, NULL);
    vkDestroyShaderModule(d->dev, ps, NULL);
}

static void drop_mid(vk_device *d, vk2_fsr *f)
{
    if (!f->mid) return;
    vk_alloc a;
    memset(&a, 0, sizeof a);
    a.v = f->mid_mem;
    /* depois que a GPU acabar o envio em que isso foi usado (a view antes: framebuffers com ela saem do cache) */
    vk2_destroy_later(d, 3, (uint64_t)(uintptr_t)f->mid_view, (vk_alloc){0});
    vk2_destroy_later(d, 2, (uint64_t)(uintptr_t)f->mid, a);
    f->mid = VK_NULL_HANDLE;
    f->mid_view = VK_NULL_HANDLE;
    f->mid_w = f->mid_h = 0;
    for (int i = 0; i < FSR_SETS; i++) f->mid_view_set[i] = VK_NULL_HANDLE;
}

void vk2_fsr_on_swapchain(vk_device *d)
{
    if (!vk2_fsr_requested()) return;
    vk2_fsr *f = d->fsr;
    if (!f) {
        f = calloc(1, sizeof *f);
        if (!f) re5_fatal("vk2", "sem memória (FSR)");
        d->fsr = f;
        f->push = (PFN_vkCmdPushConstants)vkGetDeviceProcAddr(d->dev, "vkCmdPushConstants");
        if (!f->push) re5_fatal("vk2", "sem vkCmdPushConstants (FSR)");
        (void)k_blit_ps_spv;
    }
    drop_mid(d, f);   /* o tamanho do destino mudou (ou vai mudar) */
    memset(f->log_key, 0, sizeof f->log_key);
    if (f->ok && f->fmt == d->swap_format) return;
    if (f->ok) {
        vkDestroyPipeline(d->dev, f->easu, NULL);
        vkDestroyPipeline(d->dev, f->rcas, NULL);
        f->easu = f->rcas = VK_NULL_HANDLE;
        f->ok = 0;
    }
    f->fmt = d->swap_format;
    if (!f->dsl) {
        VkDescriptorSetLayoutBinding b = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
        VkDescriptorSetLayoutCreateInfo lci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1,
                                               .pBindings = &b};
        VK_CHECK(vkCreateDescriptorSetLayout(d->dev, &lci, NULL, &f->dsl));
        VkPushConstantRange pcr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 64};
        VkPipelineLayoutCreateInfo plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                           .pSetLayouts = &f->dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr};
        VK_CHECK(vkCreatePipelineLayout(d->dev, &plci, NULL, &f->layout));
        VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * FSR_SETS};
        VkDescriptorPoolCreateInfo dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2 * FSR_SETS,
                                           .poolSizeCount = 1, .pPoolSizes = &ps};
        VK_CHECK(vkCreateDescriptorPool(d->dev, &dpci, NULL, &f->pool));
        VkDescriptorSetLayout ls[2 * FSR_SETS];
        for (int i = 0; i < 2 * FSR_SETS; i++) ls[i] = f->dsl;
        VkDescriptorSet sets[2 * FSR_SETS];
        VkDescriptorSetAllocateInfo dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = f->pool,
                                            .descriptorSetCount = 2 * FSR_SETS, .pSetLayouts = ls};
        VK_CHECK(vkAllocateDescriptorSets(d->dev, &dsai, sets));
        for (int i = 0; i < FSR_SETS; i++) {
            f->set_bb[i] = sets[i];
            f->set_mid[i] = sets[FSR_SETS + i];
            f->bb_view[i] = VK_NULL_HANDLE;
        }
    }
    make_pipe(d, f, k_fsr_easu_spv, sizeof k_fsr_easu_spv, &f->easu);
    make_pipe(d, f, k_fsr_rcas_spv, sizeof k_fsr_rcas_spv, &f->rcas);
    f->ok = 1;
    const vk2_fsr_opts *o = vk2_fsr_options();
    RE5_INFO("vk2", "FSR 1.0 ligado (RE5VK2_FSR=1): EASU%s, nitidez %.2f, %s; swapchain %ux%u",
             vk2_fsr_rcas_on(o->sharp) ? " + RCAS" : "", (double)o->sharp,
             o->fill ? "preenche a tela" : "mantém a proporção (barras)", d->swap_extent.width, d->swap_extent.height);
}

static void ensure_mid(vk_device *d, vk2_fsr *f, uint32_t w, uint32_t h)
{
    if (f->mid && f->mid_w == w && f->mid_h == h) return;
    drop_mid(d, f);
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f->fmt,
        .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    f->mid = vk2_mem_image_create(&ci, "re5vk.fsr_intermediaria", &f->mid_mem);
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = f->mid,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f->fmt,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VK_CHECK(vkCreateImageView(d->dev, &vi, NULL, &f->mid_view));
    f->mid_w = w;
    f->mid_h = h;
}

static void set_image(vk_device *d, VkDescriptorSet set, VkImageView view, VkImageLayout layout)
{
    VkDescriptorImageInfo dii = {.sampler = d->present_sampler, .imageView = view, .imageLayout = layout};
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0,
                              .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                              .pImageInfo = &dii};
    vkUpdateDescriptorSets(d->dev, 1, &w, 0, NULL);
}

static void img_barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags ss,
                        VkPipelineStageFlags ds, VkAccessFlags sa, VkAccessFlags da)
{
    VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = sa, .dstAccessMask = da, .oldLayout = from,
        .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    vkCmdPipelineBarrier(cb, ss, ds, 0, 0, NULL, 0, NULL, 1, &b);
}

/* Um passe de tela cheia (triângulo) no retângulo rect do alvo (view, extent). clear: limpa o alvo inteiro (barras). */
static void draw_pass(vk_device *d, vk2_fsr *f, VkCommandBuffer cb, VkPipeline pipe, VkDescriptorSet set, VkImageView target,
                      VkExtent2D ext, const vk2_fsr_rect *rect, int clear, const float con[16])
{
    vk2_pass pass = {.ncolor = 1};
    pass.color[0] = (vk2_att){f->fmt, clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                              VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkRenderPass rp = vk2_render_pass(&pass);
    VkClearValue cv = {.color = {{0.0f, 0.0f, 0.0f, 1.0f}}};
    VkRenderPassBeginInfo rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp,
                                 .framebuffer = vk2_framebuffer(rp, &target, 1, ext), .renderArea = {{0, 0}, ext},
                                 .clearValueCount = 1, .pClearValues = &cv};
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VkViewport vp = {(float)rect->x, (float)rect->y, (float)rect->w, (float)rect->h, 0.0f, 1.0f};
    vkCmdSetViewport(cb, 0, 1, &vp);
    VkRect2D sc = {{rect->x, rect->y}, {rect->w, rect->h}};
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, f->layout, 0, 1, &set, 0, NULL);
    f->push(cb, f->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 64, con);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(cb);
}

int vk2_fsr_record_view(vk_device *d, VkCommandBuffer pcb, const vk2_fsr_src *bb, VkImage img, VkImageView view)
{
    vk2_fsr *f = d->fsr;
    if (!f || !f->ok || !bb->w || !bb->h) return 0;
    const vk2_fsr_opts *o = vk2_fsr_options();
    const VkExtent2D se = d->swap_extent;
    vk2_fsr_rect r = vk2_fsr_fit(bb->w, bb->h, se.width, se.height, o->fill);
    const int full = r.x == 0 && r.y == 0 && r.w == se.width && r.h == se.height;
    if (full && !vk2_fsr_needed(bb->w, bb->h, &r)) return 0;   /* 1:1 na tela toda: o blit de sempre é igual */
    const int rcas = vk2_fsr_rcas_on(o->sharp);
    if (rcas) ensure_mid(d, f, r.w, r.h);

    const uint32_t key[4] = {bb->w, bb->h, r.w, r.h};
    if (memcmp(key, f->log_key, sizeof key)) {
        memcpy(f->log_key, key, sizeof key);
        RE5_INFO("vk2", "FSR 1.0: %ux%u -> %ux%u em (%d,%d) de %ux%u%s", bb->w, bb->h, r.w, r.h, r.x, r.y, se.width,
                 se.height, rcas ? ", RCAS" : "");
        if (o->scale > 0.0f) {
            const float real = (float)bb->h / (float)(se.height ? se.height : 1);
            if (real < o->scale * 0.9f || real > o->scale * 1.1f)
                RE5_INFO("vk2", "FSR: RE5VK2_FSR_SCALE=%.2f pede o jogo em %.0f%% da saída, mas ele desenha a %.0f%% (a resolução vem do "
                         "config.ini do jogo, não do vk2)", (double)o->scale, (double)(o->scale * 100.0f), (double)(real * 100.0f));
        }
    }

    const int slot = d->cur + (bb->im ? 0 : VK_SLOTS);
    const VkImageLayout bb_ro = !bb->im || vk2_layout_general() ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (bb->im) vk2_img_transition(d, pcb, bb->im, 0, 1, 0, 1, bb_ro, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    if (f->bb_view[slot] != bb->view || f->bb_layout[slot] != bb_ro) {
        set_image(d, f->set_bb[slot], bb->view, bb_ro);
        f->bb_view[slot] = bb->view;
        f->bb_layout[slot] = bb_ro;
    }
    float con[16];
    vk2_fsr_easu_const(con, bb->w, bb->h, &r);

    if (rcas) {
        /* EASU -> intermediária (o retângulo inteiro dela); a escrita anterior da intermediária some (UNDEFINED) */
        if (f->mid_view_set[slot] != f->mid_view) {
            set_image(d, f->set_mid[slot], f->mid_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            f->mid_view_set[slot] = f->mid_view;
        }
        img_barrier(pcb, f->mid, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        const vk2_fsr_rect mr = {0, 0, r.w, r.h};
        float mcon[16];
        vk2_fsr_easu_const(mcon, bb->w, bb->h, &mr);
        draw_pass(d, f, pcb, f->easu, f->set_bb[slot], f->mid_view, (VkExtent2D){r.w, r.h}, &mr, 0, mcon);
        img_barrier(pcb, f->mid, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    img_barrier(pcb, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    if (rcas) {
        float rc[16] = {0};
        rc[0] = vk2_fsr_rcas_atten(o->sharp);
        rc[14] = (float)r.x;
        rc[15] = (float)r.y;
        draw_pass(d, f, pcb, f->rcas, f->set_mid[slot], view, se, &r, !full, rc);
    } else {
        draw_pass(d, f, pcb, f->easu, f->set_bb[slot], view, se, &r, !full, con);
    }
    return 1;
}

int vk2_fsr_record(vk_device *d, VkCommandBuffer pcb, vk_image *bb, VkImage img, VkImageView view)
{
    const vk2_fsr_src s = {bb, bb->view, bb->w, bb->h};
    return vk2_fsr_record_view(d, pcb, &s, img, view);
}
