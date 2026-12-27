/*
 * vk2_framegen.h - geração de quadros no Present do vk2: 1 quadro novo entre 2 reais, com os shaders do Lossless Scaling lidos da
 * cópia que o jogador comprou (Lossless.dll). Experimental e desligado por padrão: sem RE5VK2_FRAMEGEN=1 nada daqui roda.
 *
 *   RE5VK2_FRAMEGEN=1            liga
 *   RE5VK2_FRAMEGEN_DLL=<arq>    a Lossless.dll do jogador (obrigatória; sem ela o jogo para com a explicação)
 *   RE5VK2_FRAMEGEN_FLOW=0.25-1  resolução do cálculo de movimento (padrão: ~270 linhas)
 *   RE5VK2_FRAMEGEN_QUALITY=1    shaders do modo qualidade (2 a 3x o custo); padrão: desempenho
 *   RE5VK2_FRAMEGEN_FP16=0       ignora a precisão mínima de 16 bits dos shaders (diagnóstico)
 *
 * Nem os shaders nem o SPIR-V são gravados em disco: converter os 25 leva milissegundos, e o que demora (compilar no driver)
 * já fica no cache de pipelines do vk2.
 *
 * Ritmo: a GPU faz o quadro real N, analisa e gera o do meio no mesmo envio. Uma thread própria espera a GPU, mostra o gerado e,
 * meio intervalo depois, o real. O jogo não espera por isso (até 1 quadro fica na fila) e o passo de tempo dele não muda.
 */
#ifndef RE5VK2_FRAMEGEN_H
#define RE5VK2_FRAMEGEN_H

#include "vk2_core.h"

#define VK2_FRAMEGEN_IMAGES 8   /* imagens pedidas na swapchain com a geração ligada */

int vk2_framegen_requested(void);
/* A swapchain foi (re)criada, device ocioso. Na primeira vez lê a DLL. */
void vk2_framegen_on_swapchain(vk_device *d);

/* Tudo abaixo na thread do jogo, com o mutex do device. Desligado: begin/record/acquire_second devolvem 0 e acquire é o de sempre. */
int vk2_framegen_begin(vk_device *d, const vk_image *bb);                       /* antes do acquire; 1 = recriar a swapchain */
VkResult vk2_framegen_acquire(vk_device *d, VkSemaphore sem, uint32_t *idx);
int vk2_framegen_record(vk_device *d, VkCommandBuffer cb, vk_image *bb);        /* 1 = há um quadro gerado */
int vk2_framegen_acquire_second(vk_device *d, uint32_t *idx);                   /* 1 = há imagem para ele; prepara d->fg_wait/fg_signal */
void vk2_framegen_push(vk_device *d, uint32_t real, int gen);                   /* depois do submit; gen = -1: só o real */
void vk2_framegen_drain(vk_device *d);                                          /* espera a fila de apresentação esvaziar */

typedef struct { VkImage image; VkImageView view; uint32_t w, h; } vk2_framegen_src;
vk2_framegen_src vk2_framegen_output(vk_device *d);
/* Desenha o gerado na tela cheia (GPUs sem TRANSFER_DST na swapchain). Alvo em COLOR_ATTACHMENT_OPTIMAL. */
void vk2_framegen_draw(vk_device *d, VkCommandBuffer cb, VkImageView target);

#endif
