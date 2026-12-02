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
    CHECK(!i.visible);   /* VOLTAR é o B do menu: só no menu */
    fresh(0);
    /* os controles ficam sempre visíveis: no menu também (e em vídeos/carregamentos, que são um dos dois contextos) */
    for (int c = 0; c < RE5_TUI_COUNT; c++) {
        if (c == RE5_TUI_MENU_OK) continue;
        re5_tui_info_get(c, &i);
        CHECK(i.visible);
    }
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
    /* padrão: controle físico ou teclado em uso NÃO escondem os botões (sempre visíveis) */
    re5_tui_set_source(RE5_INPUT_PAD);
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(i.visible);
    re5_tui_set_source(RE5_INPUT_KBM);
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(i.visible);
    re5_tui_set_option("hide_with_pad", 1);   /* opção do usuário */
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
    CHECK(menu > 300);   /* no menu os controles continuam desenhados */
    fresh(1);
    CHECK(re5_tui_build(640, 360, v, 30) <= 30);   /* nunca passa do limite */
    re5_tui_set_source(RE5_INPUT_PAD);
    CHECK(re5_tui_build(640, 360, NULL, 0) > 300);   /* padrão: controle físico não esconde */
    re5_tui_set_option("hide_with_pad", 1);
    re5_tui_set_source(RE5_INPUT_PAD);
    CHECK_EQ_U32(re5_tui_build(640, 360, NULL, 0), 0);   /* escondido pelo usuário: nada */
}

/* ---- novos: painel lateral, transparência, analógico, virada rápida, robustez, custo ---- */

static uint32_t max_alpha(const re5_lan_vtx *v, uint32_t n)
{
    uint32_t m = 0;
    for (uint32_t k = 0; k < n; k++)
        if ((v[k].color >> 24) > m) m = v[k].color >> 24;
    return m;
}

static void test_opacity(void)
{
    static re5_lan_vtx v[20000];
    fresh(1);
    re5_tui_set_option("opacity", 1.0f);
    uint32_t n = re5_tui_build(640, 360, v, 20000);
    uint32_t hi = max_alpha(v, n);
    CHECK(hi >= 0.85f * 255);
    re5_tui_set_option("opacity", 0.5f);
    n = re5_tui_build(640, 360, v, 20000);
    uint32_t mid = max_alpha(v, n);
    CHECK(mid <= 0.5f * 1.18f * 255 + 1 && mid >= 0.4f * 255);   /* proporcional: vale para todos os botões e o analógico */
    /* 1%: piso do controle deslizante (antes era 20%); abaixo disso fica preso em 1% */
    re5_tui_set_option("opacity", 0.01f);
    n = re5_tui_build(640, 360, v, 20000);
    CHECK(max_alpha(v, n) <= 0.01f * 1.18f * 255 + 1.5f);
    re5_tui_set_option("opacity", -3.0f);
    n = re5_tui_build(640, 360, v, 20000);
    CHECK(max_alpha(v, n) <= 4);
    re5_tui_set_option("opacity", 0.2f);
    n = re5_tui_build(640, 360, v, 20000);
    CHECK(max_alpha(v, n) <= 0.2f * 1.18f * 255 + 1);
}

static void test_panel(void)
{
    fresh(1);
    re5_tui_info f;
    re5_tui_info_get(RE5_TUI_FIRE, &f);
    down(1, f.x, f.y);
    CHECK_EQ_U32(trig(0), 255);   /* atirando */
    down(2, 0.10f, 0.60f);
    move(2, 0.14f, 0.45f);
    CHECK(axis(1) > 0);
    re5_tui_set_panel(1);   /* abrir o painel solta tudo (botão não pode ficar preso) */
    CHECK_EQ_U32(trig(0), 0);
    CHECK_EQ_U32(trig(1), 0);
    CHECK_EQ_U32(axis(0), 0);
    CHECK_EQ_U32(axis(1), 0);
    CHECK_EQ_U32(buttons(), 0);
    up(1, f.x, f.y);
    up(2, 0.14f, 0.45f);
    /* com o painel aberto o jogo não recebe toque, nem clique de menu */
    tap_ctl(3, RE5_TUI_RUN);
    CHECK_EQ_U32(buttons(), 0);
    down(4, 0.5f, 0.5f);
    up(4, 0.5f, 0.5f);
    re5_touch_ptr_event ev;
    CHECK(!re5_touch_take_pointer(&ev));
    /* o desenho continua (a transparência se vê ao vivo enquanto o painel está aberto) */
    CHECK(re5_tui_build(640, 360, NULL, 0) > 300);
    re5_tui_set_panel(0);
    tap_ctl(3, RE5_TUI_RUN);
    CHECK_EQ_U32(buttons(), RE5_TOUCH_A);
}

static void test_stick_modes(void)
{
    /* flutuante (padrão): a base nasce onde o dedo tocou */
    fresh(1);
    down(1, 0.20f, 0.50f);
    move(1, 0.20f, 0.40f);
    CHECK(axis(1) > 15000);
    up(1, 0.20f, 0.40f);
    /* fixo: só pega dentro da área do analógico; fora dela o lado esquerdo não faz nada */
    fresh(1);
    re5_tui_set_option("stick_mode", 1);
    re5_tui_info s;
    re5_tui_info_get(RE5_TUI_STICK, &s);
    down(1, 0.20f, 0.50f);   /* longe do centro do analógico fixo */
    move(1, 0.20f, 0.40f);
    CHECK_EQ_U32(axis(1), 0);
    up(1, 0.20f, 0.40f);
    down(2, s.x, s.y);       /* no centro: nada */
    CHECK_EQ_U32(axis(1), 0);
    float r = s.size * 0.5f;   /* alturas de tela */
    move(2, s.x, s.y - r * 0.9f);     /* empurra para cima quase até a borda */
    CHECK(axis(1) > 20000);
    move(2, s.x, s.y - r * 1.2f);     /* além do raio: fica no máximo e a base não anda */
    CHECK(axis(1) >= 32000);
    re5_tui_info s2;
    re5_tui_info_get(RE5_TUI_STICK, &s2);
    CHECK(fabsf(s2.x - s.x) < 1e-5f && fabsf(s2.y - s.y) < 1e-5f);
    up(2, s.x, s.y - r * 1.2f);
    CHECK_EQ_U32(axis(1), 0);
    /* fixo + câmera: o lado direito continua girando a câmera */
    down(3, 0.60f, 0.40f);
    for (int k = 0; k < 6; k++) {
        T_MS += 16;
        move(3, 0.60f + 0.012f * (k + 1), 0.40f);
        re5_tui_tick(T_MS);
    }
    CHECK(axis(2) > 8000);
    up(3, 0.672f, 0.40f);
}

static void test_stick_response(void)
{
    /* zona morta configurável */
    fresh(1);
    re5_tui_set_option("stick_dead", 0.30f);
    down(1, 0.20f, 0.50f);
    re5_tui_info s;
    re5_tui_info_get(RE5_TUI_STICK, &s);
    float r = s.size * 0.5f;
    float ax = 0.20f;
    move(1, ax, 0.50f - r * 0.2f);   /* 20% do raio: dentro de 30% */
    CHECK_EQ_U32(axis(1), 0);
    move(1, ax, 0.50f - r * 0.65f);  /* 65%: (0.65-0.3)/0.7 = 50% */
    int lin = axis(1);
    CHECK(lin > 15000 && lin < 17500);
    up(1, ax, 0.50f - r * 0.65f);
    /* curva > 1 (mais fina no meio), < 1 (mais sensível) */
    float curve[2] = {2.0f, 0.5f};
    int out[2];
    for (int k = 0; k < 2; k++) {
        fresh(1);
        re5_tui_set_option("stick_curve", curve[k]);
        down(1, 0.20f, 0.50f);
        move(1, 0.20f, 0.50f - r * 0.55f);   /* (0.55-0.1)/0.9 = 50% linear */
        out[k] = axis(1);
        up(1, 0.20f, 0.50f - r * 0.55f);
    }
    CHECK(out[0] < lin * 0.6f);   /* 0.5^2 = 25% */
    CHECK(out[1] > lin * 1.2f);   /* 0.5^0.5 = 71% */
    /* tamanho do analógico (raio de alcance) */
    fresh(1);
    re5_tui_info a, b;
    re5_tui_info_get(RE5_TUI_STICK, &a);
    re5_tui_set_option("stick_size", 1.5f);
    re5_tui_info_get(RE5_TUI_STICK, &b);
    CHECK(fabsf(b.size / a.size - 1.5f) < 0.01f);
    re5_tui_set_option("stick_size", 9.0f);   /* preso a 2x */
    re5_tui_info_get(RE5_TUI_STICK, &b);
    CHECK(fabsf(b.size / a.size - 2.0f) < 0.01f);
}

static void test_quick_turn(void)
{
    fresh(1);
    re5_tui_info q;
    re5_tui_info_get(RE5_TUI_QTURN, &q);
    CHECK(q.visible);
    tap_ctl(1, RE5_TUI_QTURN);   /* um toque = um pulso de "para trás + A" */
    CHECK_EQ_U32(buttons() & RE5_TOUCH_A, RE5_TOUCH_A);
    CHECK(axis(1) < -30000);
    T_MS += 200;
    re5_tui_tick(T_MS);
    CHECK_EQ_U32(buttons() & RE5_TOUCH_A, RE5_TOUCH_A);
    T_MS += 150;
    re5_tui_tick(T_MS);
    CHECK_EQ_U32(buttons(), 0);
    CHECK_EQ_U32(axis(1), 0);
    /* trocar de contexto no meio do pulso solta tudo */
    tap_ctl(1, RE5_TUI_QTURN);
    re5_tui_set_gameplay(0, T_MS);
    CHECK_EQ_U32(buttons(), 0);
    CHECK_EQ_U32(axis(1), 0);
}

static void test_hide_button(void)
{
    fresh(1);
    re5_tui_set_option("hide_knife", 1);
    re5_tui_info i;
    re5_tui_info_get(RE5_TUI_KNIFE, &i);
    CHECK(!i.visible);
    tap_ctl(1, RE5_TUI_KNIFE);   /* escondido não responde */
    CHECK_EQ_U32(buttons(), 0);
    re5_tui_set_option("hide_with_pad", 0);   /* não confundir com hide_<id> */
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(i.visible);
    re5_tui_set_option("hide_knife", 0);
    tap_ctl(1, RE5_TUI_KNIFE);
    CHECK_EQ_U32(buttons(), RE5_TOUCH_LB);
    /* o analógico não esconde */
    re5_tui_set_option("hide_stick", 1);
    re5_tui_info_get(RE5_TUI_STICK, &i);
    CHECK(i.visible);
}

static void test_robustness(void)
{
    re5_tui_info f;
    /* o mesmo id de dedo chega duas vezes sem UP: o botão do primeiro não pode ficar preso */
    fresh(1);
    re5_tui_info_get(RE5_TUI_FIRE, &f);
    down(1, f.x, f.y);
    CHECK_EQ_U32(trig(0), 255);
    down(1, 0.60f, 0.40f);   /* o mesmo id em outro lugar */
    CHECK_EQ_U32(trig(0), 0);
    CHECK_EQ_U32(trig(1), 0);
    up(1, 0.60f, 0.40f);
    CHECK_EQ_U32(buttons(), 0);
    /* cancelar (janela sem foco, segundo plano): tudo solto, interruptores desligados */
    fresh(1);
    re5_tui_info_get(RE5_TUI_FIRE, &f);
    down(1, f.x, f.y);
    down(2, 0.10f, 0.60f);
    move(2, 0.14f, 0.45f);
    tap_ctl(3, RE5_TUI_RUN);
    re5_tui_finger(RE5_TUI_CANCEL, 0, 0, 0, T_MS);
    CHECK_EQ_U32(trig(1), 0);
    CHECK_EQ_U32(axis(0), 0);
    CHECK_EQ_U32(axis(1), 0);
    CHECK_EQ_U32(buttons(), 0);
    /* o dedo do analógico passa por cima de um botão: continua sendo o analógico */
    fresh(1);
    down(1, 0.10f, 0.60f);
    re5_tui_info a;
    re5_tui_info_get(RE5_TUI_RUN, &a);
    move(1, 0.14f, 0.50f);
    CHECK(axis(1) > 0);
    move(1, a.x, a.y);   /* em cima do botão CORRE */
    CHECK_EQ_U32(buttons(), 0);   /* o botão não foi apertado */
    up(1, a.x, a.y);
    /* doze dedos no jogo: os que passam de dez são ignorados sem estragar nada */
    fresh(1);
    for (int k = 0; k < 12; k++) down(100 + k, 0.55f + 0.01f * k, 0.30f);
    for (int k = 0; k < 12; k++) up(100 + k, 0.55f + 0.01f * k, 0.30f);
    CHECK_EQ_U32(buttons(), 0);
    CHECK_EQ_U32(axis(2), 0);
}

static void test_apply_file(void)
{
    const char *p1 = "touch_ui_apply1.cfg", *p2 = "touch_ui_apply2.cfg";
    FILE *fp = fopen(p1, "w");
    CHECK(fp != NULL);
    if (!fp) return;
    fputs("opacity=0.3\nfire=0.40,0.50,1.5\nstick_mode=1\nhide_map=1\nstick_dead=0.2\n", fp);
    fclose(fp);
    fp = fopen(p2, "w");
    CHECK(fp != NULL);
    if (!fp) return;
    fputs("scale=1.0\n", fp);   /* sem nada do primeiro: tudo volta ao padrão */
    fclose(fp);
    fresh(1);
    CHECK(re5_tui_apply_file(p1));
    re5_tui_info i;
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(fabsf(i.x - 0.40f) < 0.01f);
    re5_tui_info_get(RE5_TUI_MAP, &i);
    CHECK(!i.visible);
    CHECK(re5_tui_apply_file(p2));
    re5_tui_info_get(RE5_TUI_FIRE, &i);
    CHECK(fabsf(i.x - 0.285f) < 0.01f);   /* voltou ao padrão */
    re5_tui_info_get(RE5_TUI_MAP, &i);
    CHECK(i.visible);
    CHECK(!re5_tui_apply_file("nao_existe.cfg"));
    remove(p1);
    remove(p2);
}

static void test_cost(void)
{
    static re5_lan_vtx v[16384];   /* o vetor do touch_ui_draw.c (MAX_VTX): estourar corta botões em silêncio */
    fresh(1);
    uint32_t base = re5_tui_stat_rebuilds();
    uint32_t n = re5_tui_build(1280, 720, v, 16384);
    CHECK(n > 300 && n < 16384);
    CHECK_EQ_U32(re5_tui_stat_rebuilds(), base + 1);
    /* quadros parados (nenhum dedo, nada mudou): zero trabalho de geometria */
    for (int k = 0; k < 100; k++) CHECK_EQ_U32(re5_tui_build(1280, 720, v, 16384), n);
    CHECK_EQ_U32(re5_tui_stat_rebuilds(), base + 1);
    T_MS += 16;
    re5_tui_tick(T_MS);   /* o tique sem mudança visual também não regera */
    CHECK_EQ_U32(re5_tui_build(1280, 720, v, 16384), n);
    CHECK_EQ_U32(re5_tui_stat_rebuilds(), base + 1);
    tap_ctl(1, RE5_TUI_AIM);    /* ligou o interruptor: regera uma vez */
    re5_tui_build(1280, 720, v, 16384);
    CHECK_EQ_U32(re5_tui_stat_rebuilds(), base + 2);
    re5_tui_build(1280, 720, v, 16384);
    CHECK_EQ_U32(re5_tui_stat_rebuilds(), base + 2);
    re5_tui_set_option("opacity", 0.4f);   /* opção nova também invalida */
    re5_tui_build(1280, 720, v, 16384);
    CHECK_EQ_U32(re5_tui_stat_rebuilds(), base + 3);
    re5_tui_build(1366, 720, v, 16384);    /* outro back buffer */
    CHECK_EQ_U32(re5_tui_stat_rebuilds(), base + 4);
    /* pior caso: dedo no analógico */
    fresh(1);
    down(1, 0.10f, 0.60f);
    move(1, 0.14f, 0.45f);
    uint32_t worst = re5_tui_build(1280, 720, v, 16384);
    CHECK(worst < 16384 * 7 / 10);   /* folga de 30% sob o limite do vetor */
    up(1, 0.14f, 0.45f);
    /* medida: custo de gerar o vetor inteiro e de ver "nada mudou" (no host; o A54 é bem mais lento) */
    uint64_t f0 = SDL_GetPerformanceFrequency();
    uint64_t t0 = SDL_GetPerformanceCounter();
    const int N = 2000;
    for (int k = 0; k < N; k++) {
        re5_tui_set_option("opacity", (k & 1) ? 0.5f : 0.6f);   /* força a regeração */
        re5_tui_build(1280, 720, v, 16384);
    }
    uint64_t t1 = SDL_GetPerformanceCounter();
    for (int k = 0; k < N; k++) re5_tui_build(1280, 720, v, 16384);   /* assinatura igual */
    uint64_t t2 = SDL_GetPerformanceCounter();
    printf("touch_ui custo (host): %u vertices (%u triangulos, %u bytes por quadro no DrawPrimitiveUP); "
           "regerar = %.1f us, quadro parado = %.2f us\n",
           n, n / 3, (unsigned)(n * sizeof v[0]), (double)(t1 - t0) * 1e6 / f0 / N, (double)(t2 - t1) * 1e6 / f0 / N);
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
    test_opacity();
    test_panel();
    test_stick_modes();
    test_stick_response();
    test_quick_turn();
    test_hide_button();
    test_robustness();
    test_apply_file();
    test_cost();
    CHECK_DONE();
}
