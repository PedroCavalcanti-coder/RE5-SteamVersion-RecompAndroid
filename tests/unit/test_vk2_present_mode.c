/* vk2_present_mode.h: ordem dos modos de apresentação por RE5VK2_PRESENT, pedido do jogo e plataforma. */
#include "check.h"
#include "../../runtime/src/gfx/vk2/vk2_present_mode.h"

#define IMM VK_PRESENT_MODE_IMMEDIATE_KHR
#define MBX VK_PRESENT_MODE_MAILBOX_KHR
#define FIF VK_PRESENT_MODE_FIFO_KHR

static int same(const VkPresentModeKHR m[3], VkPresentModeKHR a, VkPresentModeKHR b, VkPresentModeKHR c)
{
    return m[0] == a && m[1] == b && m[2] == c;
}

int main(void)
{
    VkPresentModeKHR m[3];
    /* "off": vsync desligado nas duas plataformas, com ou sem pedido do jogo; no Android vira MAILBOX (sem IMMEDIATE) */
    for (int android = 0; android < 2; android++)
        for (int game = 0; game < 2; game++) {
            vk2_present_modes("off", game, android, m);
            CHECK(same(m, IMM, MBX, FIF));
        }
    /* como o jogo pedir: sem vsync -> IMMEDIATE; reserva FIFO no Android, MAILBOX no PC */
    vk2_present_modes(NULL, 1, 1, m);
    CHECK(same(m, IMM, FIF, FIF));
    vk2_present_modes("", 1, 0, m);
    CHECK(same(m, IMM, MBX, FIF));
    /* jogo com vsync: FIFO */
    vk2_present_modes(NULL, 0, 1, m);
    CHECK(same(m, FIF, FIF, FIF));
    /* forçados */
    vk2_present_modes("fifo", 1, 0, m);
    CHECK(same(m, FIF, FIF, FIF));
    vk2_present_modes("mailbox", 0, 1, m);
    CHECK(same(m, MBX, FIF, FIF));
    vk2_present_modes("immediate", 0, 1, m);
    CHECK(same(m, IMM, FIF, FIF));
    CHECK_DONE();
}
