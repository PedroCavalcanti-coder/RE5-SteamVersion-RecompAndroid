/*
 * port_tweaks.c - Ajustes do port (camera da Sheva, mira/laser e filtro de cor).
 *
 * Wraps nativos do guest (config/wraps.txt):
 *   0x0083D530  cPlCamera::setCameraMode (thiscall, ret 8)
 *               Checa byte [player + 0x1AF9] (1 apenas nas 9 skins da Sheva).
 *               Com camera_sheva == RE5_SHEVA_CAM_RIGHT, zera temporariamente
 *               [player + 0x1AF9] apenas durante o calculo da camera para
 *               posiciona-la no ombro direito sem alterar animacoes de mao.
 *   0x00B76B00  cPlayer::updateLaserSightAndReticle (thiscall, ret 0)
 *               Sincroniza preferencia de mira do mouse/controle (Auto/Laser/Cruz).
 *   0x00A7E7E0  uPlLaserSight::draw (thiscall, ret 4)
 *               Oculta mira no modo Oculta e aplica cor customizada / Ciclo RGB
 *               nos vetores RGBA do ponto (+0x270) e feixe 3D (+0x2A0, +0x2C0).
 *   0x007C2F80  uBioFilter::apply (thiscall, ret 4)
 *               Remove filtro verde/sepia das fases nos modos Sem Filtro.
 *   0x00483030  uColorCorrectFilter::draw (thiscall, ret 4)
 *               Aplica matriz de cor quente/amarela no modo Filtro Amarelo ou
 *               pula o pos-processamento no modo Sem Filtro (Total).
 */
#include "re5/port_tweaks.h"
#include "re5/port_config.h"
#include "re5/runtime.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef RE5_LIFTED
#define RE5_LIFTED
#endif

static re5_port_tweaks_cfg g_cfg;
static int g_inited = 0;

static int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void re5_port_tweaks_defaults(re5_port_tweaks_cfg *cfg)
{
    if (!cfg) return;
    cfg->camera_sheva = RE5_SHEVA_CAM_RIGHT; /* Ativado por padrao conforme pedido */
    cfg->reticle_mode = RE5_RETICLE_AUTO;
    cfg->laser_color  = RE5_LASER_COLOR_ORIGINAL;
    cfg->color_filter = RE5_FILTER_ORIGINAL;
}

void re5_port_tweaks_init(void)
{
    re5_port_tweaks_defaults(&g_cfg);
    g_cfg.camera_sheva = clamp_int(
        re5_port_get_int("tweaks", "camera_sheva", RE5_SHEVA_CAM_RIGHT),
        0, RE5_SHEVA_CAM_COUNT - 1);
    g_cfg.reticle_mode = clamp_int(
        re5_port_get_int("tweaks", "reticle_mode", RE5_RETICLE_AUTO),
        0, RE5_RETICLE_COUNT - 1);
    g_cfg.laser_color = clamp_int(
        re5_port_get_int("tweaks", "laser_color", RE5_LASER_COLOR_ORIGINAL),
        0, RE5_LASER_COLOR_COUNT - 1);
    g_cfg.color_filter = clamp_int(
        re5_port_get_int("tweaks", "color_filter", RE5_FILTER_ORIGINAL),
        0, RE5_FILTER_COUNT - 1);
    g_inited = 1;
}

static void ensure_init(void)
{
    if (!g_inited) re5_port_tweaks_init();
}

const re5_port_tweaks_cfg *re5_port_tweaks_get(void)
{
    ensure_init();
    return &g_cfg;
}

void re5_port_tweaks_set(const re5_port_tweaks_cfg *cfg)
{
    ensure_init();
    if (!cfg) return;
    g_cfg.camera_sheva = clamp_int(cfg->camera_sheva, 0, RE5_SHEVA_CAM_COUNT - 1);
    g_cfg.reticle_mode = clamp_int(cfg->reticle_mode, 0, RE5_RETICLE_COUNT - 1);
    g_cfg.laser_color  = clamp_int(cfg->laser_color,  0, RE5_LASER_COLOR_COUNT - 1);
    g_cfg.color_filter = clamp_int(cfg->color_filter, 0, RE5_FILTER_COUNT - 1);
}

void re5_port_tweaks_sync_ini(void)
{
    ensure_init();
    char buf[16];
    snprintf(buf, sizeof buf, "%d", g_cfg.camera_sheva);
    re5_port_set("tweaks", "camera_sheva", buf);
    snprintf(buf, sizeof buf, "%d", g_cfg.reticle_mode);
    re5_port_set("tweaks", "reticle_mode", buf);
    snprintf(buf, sizeof buf, "%d", g_cfg.laser_color);
    re5_port_set("tweaks", "laser_color", buf);
    snprintf(buf, sizeof buf, "%d", g_cfg.color_filter);
    re5_port_set("tweaks", "color_filter", buf);
}

/* Converte matiz HSV (0..360 graus, S=1, V=1) para RGB. */
static void hue_to_rgb(float deg, float out_rgb[3])
{
    while (deg < 0.0f) deg += 360.0f;
    while (deg >= 360.0f) deg -= 360.0f;
    float h = deg / 60.0f;
    int sec = (int)h;
    float f = h - (float)sec;
    float q = 1.0f - f;
    switch (sec) {
    case 0: out_rgb[0] = 1.0f; out_rgb[1] = f;    out_rgb[2] = 0.0f; break;
    case 1: out_rgb[0] = q;    out_rgb[1] = 1.0f; out_rgb[2] = 0.0f; break;
    case 2: out_rgb[0] = 0.0f; out_rgb[1] = 1.0f; out_rgb[2] = f;    break;
    case 3: out_rgb[0] = 0.0f; out_rgb[1] = q;    out_rgb[2] = 1.0f; break;
    case 4: out_rgb[0] = f;    out_rgb[1] = 0.0f; out_rgb[2] = 1.0f; break;
    default:out_rgb[0] = 1.0f; out_rgb[1] = 0.0f; out_rgb[2] = q;    break;
    }
}

void re5_port_tweaks_laser_rgb(int color_mode, uint32_t time_ms, float out_rgb[3])
{
    if (!out_rgb) return;
    switch (color_mode) {
    case RE5_LASER_COLOR_GREEN:
        out_rgb[0] = 0.12f; out_rgb[1] = 1.00f; out_rgb[2] = 0.22f;
        break;
    case RE5_LASER_COLOR_CYAN:
        out_rgb[0] = 0.12f; out_rgb[1] = 0.78f; out_rgb[2] = 1.00f;
        break;
    case RE5_LASER_COLOR_YELLOW:
        out_rgb[0] = 1.00f; out_rgb[1] = 0.86f; out_rgb[2] = 0.10f;
        break;
    case RE5_LASER_COLOR_PURPLE:
        out_rgb[0] = 0.86f; out_rgb[1] = 0.20f; out_rgb[2] = 1.00f;
        break;
    case RE5_LASER_COLOR_WHITE:
        out_rgb[0] = 0.96f; out_rgb[1] = 0.98f; out_rgb[2] = 1.00f;
        break;
    case RE5_LASER_COLOR_RGB: {
        /* Ciclo completo a cada 6 segundos (igual ao Enhanced Movement). */
        float deg = (float)(time_ms % 6000u) * (360.0f / 6000.0f);
        hue_to_rgb(deg, out_rgb);
        break;
    }
    case RE5_LASER_COLOR_ORIGINAL:
    default:
        out_rgb[0] = 1.00f; out_rgb[1] = 0.08f; out_rgb[2] = 0.08f;
        break;
    }
}

/* --- Helpers de leitura/escrita de float na memoria do guest --- */
static inline float rd_f32(uint32_t addr)
{
    uint32_t u = rd32(addr);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static inline void wr_f32(uint32_t addr, float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    wr32(addr, u);
}

static inline int valid_guest_ptr(uint32_t p)
{
    return p >= 0x00400000u && p < 0x7FFF0000u;
}

/* =========================================================================
 * 1. CAMERA DA SHEVA (L_0083D530 — cPlCamera::setCameraMode, thiscall ret 8)
 * ========================================================================= */
RE5_LIFTED void re5_wrap_0083D530(CPU *c, re5_lifted_fn orig)
{
    ensure_init();
    uint32_t cam = c->ecx;
    uint32_t pl = 0;
    uint8_t saved_side = 0;
    int patched = 0;

    if (g_cfg.camera_sheva == RE5_SHEVA_CAM_RIGHT && valid_guest_ptr(cam)) {
        pl = rd32(cam + 0x140u);
        if (valid_guest_ptr(pl)) {
            saved_side = rd8(pl + 0x1AF9u);
            if (saved_side == 1u) {
                /* Forca calculo de camera no ombro direito apenas dentro desta chamada. */
                wr8(pl + 0x1AF9u, 0u);
                patched = 1;
            }
        }
    }

    orig(c);

    if (patched) {
        wr8(pl + 0x1AF9u, saved_side);
    }
}

/* =========================================================================
 * 2. TIPO DE MIRA (L_00B76B00 — cPlayer::updateLaserSightAndReticle)
 * ========================================================================= */
RE5_LIFTED void re5_wrap_00B76B00(CPU *c, re5_lifted_fn orig)
{
    ensure_init();

    /* Sincroniza a preferencia nativa de mira do mouse (sPl + slot*0x8C74 + 0x95):
     * 0 = Auto, 1 = Laser, 2 = Crosshair. */
    if (g_cfg.reticle_mode == RE5_RETICLE_LASER || g_cfg.reticle_mode == RE5_RETICLE_CROSSHAIR) {
        uint32_t cfg_mgr = rd32(0x011B2158u);
        if (valid_guest_ptr(cfg_mgr)) {
            uint32_t slot = rd32(cfg_mgr + 0x20u);
            if (slot <= 3u) {
                uint32_t opt_addr = cfg_mgr + slot * 0x8C74u + 0x95u;
                uint8_t want = (g_cfg.reticle_mode == RE5_RETICLE_LASER) ? 1u : 2u;
                if (rd8(opt_addr) != want) wr8(opt_addr, want);
            }
        }
    }

    orig(c);
}

/* =========================================================================
 * 3. COR DO LASER & OCULTAR MIRA (L_00A7E7E0 — uPlLaserSight::draw, ret 4)
 * ========================================================================= */
RE5_LIFTED void re5_wrap_00A7E7E0(CPU *c, re5_lifted_fn orig)
{
    ensure_init();

    if (g_cfg.reticle_mode == RE5_RETICLE_HIDDEN) {
        /* Pula desenho do laser e do ponto/mira (thiscall ret 4 -> pop ret + 4). */
        c->esp += 8u;
        return;
    }

    uint32_t self = c->ecx;
    int force_beam = 0;
    uint8_t saved_2fa = 0;
    int color_patched = 0;
    float saved_270[3], saved_2a0[3], saved_2c0[3];

    if (valid_guest_ptr(self)) {
        /* Em "Sempre Laser", garante que o modo de desenho do feixe 3D fique ativo. */
        if (g_cfg.reticle_mode == RE5_RETICLE_LASER) {
            saved_2fa = rd8(self + 0x2FAu);
            if (saved_2fa != 0u) {
                wr8(self + 0x2FAu, 0u);
                force_beam = 1;
            }
        }

        /* Cor customizada do feixe 3D e do ponto/glare do laser. */
        if (g_cfg.laser_color != RE5_LASER_COLOR_ORIGINAL) {
            float rgb[3];
            uint32_t now_ms = SDL_GetTicks();
            re5_port_tweaks_laser_rgb(g_cfg.laser_color, now_ms, rgb);

            for (int i = 0; i < 3; i++) {
                saved_270[i] = rd_f32(self + 0x270u + (uint32_t)i * 4u);
                saved_2a0[i] = rd_f32(self + 0x2A0u + (uint32_t)i * 4u);
                saved_2c0[i] = rd_f32(self + 0x2C0u + (uint32_t)i * 4u);

                /* Ponto/glare 3D (+0x270) */
                wr_f32(self + 0x270u + (uint32_t)i * 4u, rgb[i]);
                /* Halo externo do feixe (+0x2A0) */
                wr_f32(self + 0x2A0u + (uint32_t)i * 4u, rgb[i]);
                /* Nucleo interno do feixe (+0x2C0, levemente mais claro) */
                float core = rgb[i] * 0.65f + 0.35f;
                wr_f32(self + 0x2C0u + (uint32_t)i * 4u, core > 1.0f ? 1.0f : core);
            }
            color_patched = 1;
        }
    }

    orig(c);

    if (color_patched) {
        for (int i = 0; i < 3; i++) {
            wr_f32(self + 0x270u + (uint32_t)i * 4u, saved_270[i]);
            wr_f32(self + 0x2A0u + (uint32_t)i * 4u, saved_2a0[i]);
            wr_f32(self + 0x2C0u + (uint32_t)i * 4u, saved_2c0[i]);
        }
    }
    if (force_beam) {
        wr8(self + 0x2FAu, saved_2fa);
    }
}

/* =========================================================================
 * 4. FILTRO DE COR 1 (L_007C2F80 — uBioFilter::apply, thiscall ret 4)
 * ========================================================================= */
RE5_LIFTED void re5_wrap_007C2F80(CPU *c, re5_lifted_fn orig)
{
    ensure_init();
    if (g_cfg.color_filter == RE5_FILTER_CLEAN || g_cfg.color_filter == RE5_FILTER_CLEAN_FULL) {
        /* Remove o filtro verde/sepia padrao da fase (mesma regra do QOL/EM). */
        c->esp += 8u;
        return;
    }
    orig(c);
}

/* =========================================================================
 * 5. FILTRO DE COR 2 (L_00483030 — uColorCorrectFilter::draw, thiscall ret 4)
 * ========================================================================= */
RE5_LIFTED void re5_wrap_00483030(CPU *c, re5_lifted_fn orig)
{
    ensure_init();
    if (g_cfg.color_filter == RE5_FILTER_CLEAN_FULL) {
        c->esp += 8u;
        return;
    }

    uint32_t self = c->ecx;
    float saved_mat[16];
    int patched = 0;

    if (g_cfg.color_filter == RE5_FILTER_YELLOW && valid_guest_ptr(self)) {
        /* A matriz 4x4 em [self + 0x330..+0x36C] multiplica a cor final do frame
         * no pixel shader de uColorCorrectFilter. Aplicamos um tom amarelo/dourado
         * quente (estilo filtro solar africano classico), multiplicando a matriz
         * atual para preservar brilho e contraste originais da cena. */
        for (int i = 0; i < 16; i++) {
            saved_mat[i] = rd_f32(self + 0x330u + (uint32_t)i * 4u);
        }
        /* Escala os canais R, G, B (colunas 0, 1, 2 da matriz) + leve calor dourado. */
        static const float kYellowGain[3] = { 1.12f, 1.04f, 0.68f };
        for (int row = 0; row < 4; row++) {
            for (int col = 0; col < 3; col++) {
                float v = saved_mat[row * 4 + col] * kYellowGain[col];
                wr_f32(self + 0x330u + (uint32_t)(row * 4 + col) * 4u, v);
            }
        }
        patched = 1;
    }

    orig(c);

    if (patched) {
        for (int i = 0; i < 16; i++) {
            wr_f32(self + 0x330u + (uint32_t)i * 4u, saved_mat[i]);
        }
    }
}
