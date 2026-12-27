/*
 * vk2_present_mode.h - ordem de preferência dos modos de apresentação do vk2 (sem estado; testada em
 * tests/unit/test_vk2_present_mode.c).
 *
 * RE5VK2_PRESENT:
 *   ""/NULL    como o jogo pedir (config.ini, VSYNC): sem vsync (D3DPRESENT_INTERVAL_IMMEDIATE) -> IMMEDIATE, senão
 *              MAILBOX, senão FIFO; com vsync, FIFO. Até 2026-12-22 a reserva no Android era o FIFO, e o jogo "sem
 *              vsync" ficava preso na taxa da tela.
 *   off        vsync desligado de verdade em qualquer plataforma: IMMEDIATE, senão MAILBOX, senão FIFO.
 *              No Android a swapchain da plataforma não tem IMMEDIATE: o "sem vsync" é o MAILBOX (BufferQueue
 *              com intervalo 0, o quadro mais novo substitui o que esperava). O bloqueio do vkQueuePresentKHR que
 *              fazia o MAILBOX ser evitado no Android cai na thread de apresentação (RE5VK2_PRESENT_THREAD,
 *              padrão no Android), não na do jogo.
 *   fifo       vsync ligado.
 *   mailbox    MAILBOX, senão FIFO.
 *   immediate  IMMEDIATE, senão FIFO.
 * O último recurso é sempre FIFO (o único que a especificação garante).
 */
#ifndef RE5VK2_PRESENT_MODE_H
#define RE5VK2_PRESENT_MODE_H

#include <string.h>
#include <vulkan/vulkan.h>

static inline void vk2_present_modes(const char *want, int game_no_vsync, int android, VkPresentModeKHR out[3])
{
    out[0] = out[1] = out[2] = VK_PRESENT_MODE_FIFO_KHR;
    if (want && !strcmp(want, "off")) {
        out[0] = VK_PRESENT_MODE_IMMEDIATE_KHR;
        out[1] = VK_PRESENT_MODE_MAILBOX_KHR;
    } else if (want && !strcmp(want, "mailbox")) {
        out[0] = VK_PRESENT_MODE_MAILBOX_KHR;
    } else if (want && !strcmp(want, "immediate")) {
        out[0] = VK_PRESENT_MODE_IMMEDIATE_KHR;
    } else if (!(want && !strcmp(want, "fifo")) && game_no_vsync) {
        out[0] = VK_PRESENT_MODE_IMMEDIATE_KHR;
        out[1] = VK_PRESENT_MODE_MAILBOX_KHR;
        (void)android;
    }
}

#endif
