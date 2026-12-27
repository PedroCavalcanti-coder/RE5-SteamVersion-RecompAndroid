/*
 * vk2_fsr.h - FSR 1.0 (EASU + RCAS) no Present do vk2. Opções e contas em vk2_fsr_math.h.
 *
 * Desligado por padrão (RE5VK2_FSR=0): nada daqui roda e o blit do Present fica intacto. Ligado, o Present
 * troca o vkCmdBlitImage por passes de fragmento (a imagem da swapchain não tem STORAGE, então não é compute):
 *   EASU (back buffer -> imagem da swapchain)                       com RE5VK2_FSR_SHARP=0
 *   EASU (back buffer -> imagem intermediária) + RCAS (-> swapchain) com nitidez > 0
 * Os shaders são o SPIR-V de vk2_fsr_spv.h (scripts/gen_vk2_fsr_spv.py).
 */
#ifndef RE5VK2_FSR_H
#define RE5VK2_FSR_H

#include "vk2_core.h"
#include "vk2_fsr_math.h"

/* RE5VK2_FSR=1 foi pedido (antes do device existir: o Android usa para não pedir ao compositor um buffer pequeno). */
int vk2_fsr_requested(void);

/* A swapchain foi (re)criada: (re)cria as pipelines para o formato dela e solta a imagem intermediária. Device ocioso. */
void vk2_fsr_on_swapchain(vk_device *d);

/* Grava o FSR no pcb para a imagem da swapchain img (view = a dela). Retorna 1 e deixa img em
 * COLOR_ATTACHMENT_OPTIMAL (o chamador põe em PRESENT_SRC, depois do HUD se houver); 0 = não é preciso/possível:
 * o chamador faz o blit/passe de sempre. */
int vk2_fsr_record(vk_device *d, VkCommandBuffer pcb, vk_image *bb, VkImage img, VkImageView view);
/* O mesmo para uma origem que não é do D3D9 (o quadro gerado): im = NULL, view já em GENERAL e visível ao fragmento. */
typedef struct { vk_image *im; VkImageView view; uint32_t w, h; } vk2_fsr_src;
int vk2_fsr_record_view(vk_device *d, VkCommandBuffer pcb, const vk2_fsr_src *src, VkImage img, VkImageView view);

#endif
