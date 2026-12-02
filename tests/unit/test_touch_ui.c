/*
 * test_touch_ui.c - lógica pura do toque nativo (runtime/src/win32/touch_ui.c): zonas,
 * interruptores, multitoque, câmera, menus e geometria, sem janela nem GPU.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>

#include "check.h"
#include "re5/runtime.h"
#include "re5/touch.h"
#include "re5/touch_ui.h"

const re5_func_entry re5_lifted_table[1];
const uint32_t re5_lifted_count = 0;

static uint32_t T_MS;

static void down(int64_t id, float x, float y) { re5_tui_finger(RE5_TUI_DOWN, id, x, y, T_MS); }
static void move(int64_t id, float x, float y) { re5_tui_finger(RE5_TUI_MOVE, id, x, y, T_MS); }
static void up(int64_t id, float x, float y) { re5_tui_finger(RE5_TUI_UP, id, x, y, T_MS); }

static void tap_ctl(int64_t id, int c)
{
    re5_tui_info i;
    re5_tui_info_get(c, &i);
    down(id, i.x, i.y);
    up(id, i.x, i.y);
}

static uint32_t buttons(void)
{
    uint8_t p[12] = {0};
    return re5_touch_pad(p) ? (uint32_t)(p[0] | p[1] << 8) : 0xFFFFFFFFu;
}

static int trig(int i)
{
    uint8_t p[12] = {0};
    re5_touch_pad(p);
    return p[2 + i];
}

static int axis(int i)
{
    uint8_t p[12] = {0};
    re5_touch_pad(p);
    return (int16_t)(p[4 + 2 * i] | p[5 + 2 * i] << 8);
}

static void fresh(int gameplay)
{
    re5_touch_reset();
    re5_tui_reset();
    T_MS = 1000;
    re5_tui_set_gameplay(gameplay, T_MS);
    re5_tui_tick(T_MS);
}

static void drain(void)
{
    re5_touch_ptr_event ev;
    while (re5_touch_take_pointer(&ev)) {}
}

static void test_zones_and_visibility(void)
{
    fresh(1);
    re5_tui_info i;
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(i.visible);
    re5_tui_info_get(RE5_TUI_MENU_BACK, &i);
    CHECK(!i.visible);
    fresh(0);
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(!i.visible);
    re5_tui_info_get(RE5_TUI_MENU_BACK, &i);
    CHECK(i.visible);
    re5_tui_info_get(RE5_TUI_MENU_OK, &i);
    CHECK(!i.visible);   /* OK só nos menus por botões */
    re5_tui_set_option("menu_buttons", 1);
    re5_tui_info_get(RE5_TUI_MENU_OK, &i);
    CHECK(i.visible);
    CHECK_EQ_U32(buttons(), 0);   /* o controle de toque existe desde o primeiro tick */
}

static void test_toggles(void)
{
    fresh(1);
    tap_ctl(1, RE5_TUI_RUN);
    CHECK_EQ_U32(buttons(), RE5_TOUCH_A);
    tap_ctl(1, RE5_TUI_AIM);   /* mirar desliga correr */
    CHECK_EQ_U32(buttons(), 0);
    CHECK_EQ_U32(trig(0), 255);
    re5_tui_info i;
    re5_tui_info_get(RE5_TUI_RUN, &i);
    CHECK(!i.latched);
    tap_ctl(1, RE5_TUI_AIM);   /* o segundo toque desliga */
    CHECK_EQ_U32(trig(0), 0);
    tap_ctl(1, RE5_TUI_KNIFE);
    CHECK_EQ_U32(buttons(), RE5_TOUCH_LB);
    /* arma com a faca pronta: RT sem mira (facada) */
    re5_tui_info f;
    re5_tui_info_get(RE5_TUI_FIRE, &f);
    down(2, f.x, f.y);
    CHECK_EQ_U32(trig(1), 255);
    CHECK_EQ_U32(trig(0), 0);
    up(2, f.x, f.y);
    CHECK_EQ_U32(trig(1), 0);
}

static void test_fire_rapid_and_reload(void)
{
    fresh(1);
    re5_tui_info f;
    re5_tui_info_get(RE5_TUI_FIRE, &f);
    down(1, f.x, f.y);   /* sem mira: mira primeiro, atira depois de 150 ms */
    CHECK_EQ_U32(trig(0), 255);
    CHECK_EQ_U32(trig(1), 0);
    T_MS += 160;
    re5_tui_tick(T_MS);
    CHECK_EQ_U32(trig(1), 255);
    up(1, f.x, f.y);
    CHECK_EQ_U32(trig(0), 0);
    CHECK_EQ_U32(trig(1), 0);
    /* recarregar sem mira: LT, A de 120 a 250 ms, solta tudo em 350 ms */
    tap_ctl(2, RE5_TUI_RELOAD);
    CHECK_EQ_U32(trig(0), 255);
    CHECK_EQ_U32(buttons() & RE5_TOUCH_A, 0);
    T_MS += 150;
    re5_tui_tick(T_MS);
    CHECK_EQ_U32(buttons() & RE5_TOUCH_A, RE5_TOUCH_A);
    T_MS += 250;
    re5_tui_tick(T_MS);
    CHECK_EQ_U32(buttons(), 0);
    CHECK_EQ_U32(trig(0), 0);
}

static void test_multitouch(void)
{
    fresh(1);
    /* andar (dedo 1 no lado esquerdo) + mirar (botão) + atirar (arma) ao mesmo tempo */
    down(1, 0.10f, 0.60f);
    move(1, 0.14f, 0.45f);   /* sobe e à direita */
    CHECK(axis(0) > 0);
    CHECK(axis(1) > 0);
    tap_ctl(2, RE5_TUI_AIM);
    re5_tui_info f;
    re5_tui_info_get(RE5_TUI_FIRE, &f);
    down(3, f.x, f.y);
    CHECK_EQ_U32(trig(0), 255);
    CHECK_EQ_U32(trig(1), 255);
    CHECK(axis(1) > 0);      /* o analógico continua */
    up(3, f.x, f.y);
    CHECK_EQ_U32(trig(1), 0);
    CHECK(axis(1) > 0);
    up(1, 0.14f, 0.45f);
    CHECK_EQ_U32(axis(0), 0);
    CHECK_EQ_U32(axis(1), 0);
}

static void test_stick_deadzone(void)
{
    fresh(1);
    down(1, 0.10f, 0.60f);
    move(1, 0.1005f, 0.60f);   /* dentro da zona morta */
    CHECK_EQ_U32(axis(0), 0);
    up(1, 0.1005f, 0.60f);
}

static void test_look(void)
{
    fresh(1);
    down(1, 0.60f, 0.40f);   /* lado direito, fora dos botões: câmera */
    for (int k = 0; k < 6; k++) {
        T_MS += 16;
        move(1, 0.60f + 0.012f * (k + 1), 0.40f);
        re5_tui_tick(T_MS);
    }
    CHECK(axis(2) > 8000);   /* arrastar à direita gira à direita */
    up(1, 0.672f, 0.40f);
    for (int k = 0; k < 40; k++) {
        T_MS += 16;
        re5_tui_tick(T_MS);
    }
    CHECK_EQ_U32(axis(2), 0);
    /* arrastar para cima: Y positivo (câmera para cima); invertido, negativo */
    for (int inv = 0; inv < 2; inv++) {
        fresh(1);
        re5_tui_set_option("invert_y", (float)inv);
        down(1, 0.60f, 0.45f);
        for (int k = 0; k < 6; k++) {
            T_MS += 16;
            move(1, 0.60f, 0.45f - 0.02f * (k + 1));
            re5_tui_tick(T_MS);
        }
        if (inv) CHECK(axis(3) < 0);
        else CHECK(axis(3) > 0);
    }
}

static void test_menus(void)
{
    fresh(0);
    /* toque parado em menu: clique do mouse onde tocou */
    down(1, 0.50f, 0.50f);
    up(1, 0.50f, 0.50f);
    re5_touch_ptr_event ev;
    CHECK(re5_touch_take_pointer(&ev) && ev.action == RE5_TOUCH_PTR_DOWN);
    CHECK(fabsf(ev.nx - 0.50f) < 0.001f && fabsf(ev.ny - 0.50f) < 0.001f);
    CHECK(re5_touch_take_pointer(&ev) && ev.action == RE5_TOUCH_PTR_UP);
    CHECK(!re5_touch_take_pointer(&ev));
    /* arrasto à direita vira pressionar, mover e soltar */
    down(1, 0.60f, 0.50f);
    move(1, 0.70f, 0.55f);
    up(1, 0.70f, 0.55f);
    CHECK(re5_touch_take_pointer(&ev) && ev.action == RE5_TOUCH_PTR_DOWN);
    CHECK(fabsf(ev.nx - 0.60f) < 0.001f);
    CHECK(re5_touch_take_pointer(&ev) && ev.action == RE5_TOUCH_PTR_MOVE);   /* os dois MOVE se fundem */
    CHECK(re5_touch_take_pointer(&ev) && ev.action == RE5_TOUCH_PTR_UP);
    drain();
    /* arrasto à esquerda vira analógico (navega), não clique */
    down(1, 0.20f, 0.50f);
    move(1, 0.20f, 0.35f);
    CHECK(axis(1) > 0);
    up(1, 0.20f, 0.35f);
    CHECK(!re5_touch_take_pointer(&ev));
    /* botão VOLTAR do menu = B, e não vira clique do mouse */
    re5_tui_info b;
    re5_tui_info_get(RE5_TUI_MENU_BACK, &b);
    down(2, b.x, b.y);
    CHECK_EQ_U32(buttons(), RE5_TOUCH_B);
    up(2, b.x, b.y);
    CHECK_EQ_U32(buttons(), 0);
    CHECK(!re5_touch_take_pointer(&ev));
}

static void test_inventory_and_context(void)
{
    fresh(1);
    tap_ctl(1, RE5_TUI_RUN);
    re5_tui_info inv;
    re5_tui_info_get(RE5_TUI_INVENTORY, &inv);
    down(2, inv.x, inv.y);
    CHECK_EQ_U32(buttons() & RE5_TOUCH_Y, RE5_TOUCH_Y);
    up(2, inv.x, inv.y);
    CHECK(re5_tui_inventory_mode());
    CHECK_EQ_U32(buttons(), 0);   /* abrir o inventário desliga correr */
    /* com o inventário aberto, o toque é clique direto */
    down(3, 0.5f, 0.5f);
    up(3, 0.5f, 0.5f);
    re5_touch_ptr_event ev;
    CHECK(re5_touch_take_pointer(&ev) && ev.action == RE5_TOUCH_PTR_DOWN);
    drain();
    down(2, inv.x, inv.y);   /* tocar de novo fecha */
    up(2, inv.x, inv.y);
    CHECK(!re5_tui_inventory_mode());
    /* trocar de contexto solta tudo e desliga os interruptores */
    tap_ctl(4, RE5_TUI_AIM);
    CHECK_EQ_U32(trig(0), 255);
    re5_tui_set_gameplay(0, T_MS);
    CHECK_EQ_U32(trig(0), 0);
}

static void test_hide_with_pad(void)
{
    fresh(1);
    re5_tui_info i;
    re5_tui_set_source(RE5_INPUT_PAD);
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(!i.visible);
    /* o primeiro dedo traz os botões de volta e vira o dispositivo ativo */
    down(1, 0.5f, 0.5f);
    CHECK(re5_input_active() == RE5_INPUT_TOUCH);
    re5_tui_set_source((int)re5_input_active());
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(i.visible);
    up(1, 0.5f, 0.5f);
    re5_tui_set_option("hide_with_pad", 0);
    re5_tui_set_source(RE5_INPUT_KBM);
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(i.visible);
}

static void test_layout_file(void)
{
    const char *path = "touch_ui_layout_test.cfg";
    FILE *fp = fopen(path, "w");
    CHECK(fp != NULL);
    if (!fp) return;
    fputs("opacity=0.5\nscale=1.2\nfire=0.40,0.50,1.5\nstick=2.0,0.9,1\ninvert_y=1\n", fp);
    fclose(fp);
    fresh(1);
    CHECK(re5_tui_load(path));
    re5_tui_info i;
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(fabsf(i.x - 0.40f) < 0.01f && fabsf(i.y - 0.50f) < 0.01f);
    float base = 86.0f / 411.0f * 1.2f;
    CHECK(fabsf(i.size - base * 1.5f) < 0.002f);
    re5_tui_info_get(RE5_TUI_STICK, &i);
    CHECK(i.x < 1.0f);   /* preso à tela */
    remove(path);
    CHECK(!re5_tui_load("nao_existe.cfg"));
}

static void test_build(void)
{
    static re5_lan_vtx v[20000];
    fresh(1);
    uint32_t n = re5_tui_build(640, 360, NULL, 0);
    CHECK(n > 300 && n % 3 == 0);
    uint32_t m = re5_tui_build(640, 360, v, 20000);
    CHECK(m == n);
    for (uint32_t k = 0; k < m; k++)
        CHECK(v[k].x > -50.0f && v[k].x < 700.0f && v[k].y > -50.0f && v[k].y < 400.0f);
    fresh(0);
    uint32_t menu = re5_tui_build(640, 360, NULL, 0);
    CHECK(menu < n);   /* em menu há bem menos controles */
    fresh(1);
    CHECK(re5_tui_build(640, 360, v, 30) <= 30);   /* nunca passa do limite */
    re5_tui_set_source(RE5_INPUT_PAD);
    CHECK_EQ_U32(re5_tui_build(640, 360, NULL, 0), 0);   /* escondido: nada */
}

int main(void)
{
    test_zones_and_visibility();
    test_toggles();
    test_fire_rapid_and_reload();
    test_multitouch();
    test_stick_deadzone();
    test_look();
    test_menus();
    test_inventory_and_context();
    test_hide_with_pad();
    test_layout_file();
    test_build();
    CHECK_DONE();
}
