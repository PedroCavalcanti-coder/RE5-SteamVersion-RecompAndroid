/*
 * vk2_mipgen.h - os níveis de mip que o RE5 desenha um a um, feitos por compute (vk2_mipgen.c).
 *
 * O jogo gera mips em tempo real com um passe por nível (128x128 a 1x1, um quad cada). Na Mali-G68 (A54) cada um
 * desses passes custava ~350 us de GPU a 221 MHz, quase sem depender do tamanho, e a parte 3 do benchmark tem ~115
 * passes de um draw por quadro. O mesmo nível por compute custa ~18 us, com a imagem idêntica bit a bit
 * (tools/gpu_passes no aparelho, 2026-12-23). RE5VK2_MIPGEN=0 volta ao passe.
 */
#ifndef RE5VK2_MIPGEN_H
#define RE5VK2_MIPGEN_H

#include <math.h>
#include <stdint.h>

/* Push constants de shaders/mipgen.comp. uv = u do pixel 0, du por pixel, v do pixel 0, dv por pixel. */
typedef struct { float uv[4]; int32_t size[2]; float lod, scale; int32_t mode; } vk2_mip_push;

#define VK2_MIP_COPY   0   /* PS AF2736C2 */
#define VK2_MIP_NORMAL 1   /* PS 8AA4F37A */

/* Push constants de shaders/mipcube.comp: a direção do pixel (i, j) é d0 + i*dx + j*dy. */
typedef struct { float d0[4], dx[4], dy[4], axis[4]; int32_t size[2]; float lod, weight, step, power; int32_t mode; } vk2_cube_push;

#define VK2_CUBE_MIX  2   /* PS 5E74CCE2: mistura dois cubos de reflexo */
#define VK2_CUBE_BLUR 3   /* PS 90E88E7A: borra o cubo ao longo de um eixo */

/* Estado do D3D9 num desenho de nível inteiro. Só passa o que não muda nenhum pixel: o jogo deixa ligados o teste de alfa com
 * ALWAYS e/ou o recorte do tamanho do alvo, e o t7 recusou todos os cubos por causa disso (A54, 2026-12-23). */
typedef struct { int depth, blend, scissor, clip, srgb; uint32_t alpha_func, cull, write; int32_t sc[4]; } vk2_mip_state;

static inline int vk2_mip_state_ok(const vk2_mip_state *s, uint32_t w, uint32_t h)
{
    if (s->depth || s->blend || s->clip || s->srgb || s->cull != 1u /* D3DCULL_NONE */ || s->write != 0xFu) return 0;
    if (s->alpha_func && s->alpha_func != 8u /* D3DCMP_ALWAYS */) return 0;
    return !s->scissor || (s->sc[0] <= 0 && s->sc[1] <= 0 && s->sc[2] >= (int32_t)w && s->sc[3] >= (int32_t)h);
}

/* O quad (posição de clip x, y e uv por vértice) cobre o alvo w x h inteiro e a textura é reta nele? Preenche uv e
 * devolve 1. No D3D9 o centro do pixel i fica em i: x_px = (x + 1) / 2 * w. */
static inline int vk2_mip_quad(const float (*v)[4], int n, uint32_t w, uint32_t h, float uv[4])
{
    const float e = 1.0f / 256.0f;
    float x0 = v[0][0], x1 = x0, y0 = v[0][1], y1 = y0, u[2] = {0, 0}, t[2] = {0, 0};
    int seen = 0;
    for (int i = 1; i < n; i++) {
        if (v[i][0] < x0) x0 = v[i][0];
        if (v[i][0] > x1) x1 = v[i][0];
        if (v[i][1] < y0) y0 = v[i][1];
        if (v[i][1] > y1) y1 = v[i][1];
    }
    if (!(x1 > x0) || !(y1 > y0)) return 0;
    for (int i = 0; i < n; i++) {
        int cx = v[i][0] == x1, cy = v[i][1] == y0;   /* cy: em baixo na tela */
        if ((!cx && v[i][0] != x0) || (!cy && v[i][1] != y1)) return 0;
        if (!(seen & (cx ? 2 : 1))) u[cx] = v[i][2];
        else if (fabsf(u[cx] - v[i][2]) > 1e-6f) return 0;
        if (!(seen & (cy ? 8 : 4))) t[cy] = v[i][3];
        else if (fabsf(t[cy] - v[i][3]) > 1e-6f) return 0;
        seen |= (cx ? 2 : 1) | (cy ? 8 : 4) | 16 << (cx + 2 * cy);
    }
    if (seen != 0xFF) return 0;   /* os quatro cantos */
    const float l = (x0 + 1.0f) * 0.5f * (float)w, r = (x1 + 1.0f) * 0.5f * (float)w;
    const float a = (1.0f - y1) * 0.5f * (float)h, b = (1.0f - y0) * 0.5f * (float)h;
    if (l > e || a > e || r <= (float)w - 1.0f + e || b <= (float)h - 1.0f + e) return 0;
    uv[1] = (u[1] - u[0]) / (r - l);
    uv[3] = (t[1] - t[0]) / (b - a);
    uv[0] = u[0] - l * uv[1];
    uv[2] = t[0] - a * uv[3];
    return 1;
}

/* O mesmo para uma face de cubo: v = posição de clip x, y e a direção x, y, z de cada vértice. */
static inline int vk2_cube_quad(const float (*v)[5], int n, uint32_t w, uint32_t h, vk2_cube_push *p)
{
    float q[6][4], uv[4], c[4][3];
    int seen = 0;
    if (n < 4 || n > 6) return 0;
    float x0 = v[0][0], y1 = v[0][1];
    for (int i = 1; i < n; i++) {
        if (v[i][0] < x0) x0 = v[i][0];
        if (v[i][1] > y1) y1 = v[i][1];
    }
    for (int i = 0; i < n; i++) {   /* s, t = 0 ou 1 em cada canto: vk2_mip_quad confere a forma e dá o passo por pixel */
        const int s = v[i][0] != x0, t = v[i][1] != y1, k = s + 2 * t;
        q[i][0] = v[i][0]; q[i][1] = v[i][1]; q[i][2] = (float)s; q[i][3] = (float)t;
        for (int a = 0; a < 3; a++) {
            if (!(seen & 1 << k)) c[k][a] = v[i][2 + a];
            else if (fabsf(c[k][a] - v[i][2 + a]) > 1e-6f) return 0;
        }
        seen |= 1 << k;
    }
    if (seen != 15 || !vk2_mip_quad((const float (*)[4])q, n, w, h, uv)) return 0;
    for (int a = 0; a < 3; a++) {
        const float ds = c[1][a] - c[0][a], dt = c[2][a] - c[0][a];
        if (!(fabsf(c[3][a] - c[0][a] - ds - dt) < 1e-5f)) return 0;   /* os dois triângulos no mesmo plano */
        p->dx[a] = ds * uv[1];
        p->dy[a] = dt * uv[3];
        p->d0[a] = c[0][a] + ds * uv[0] + dt * uv[2];
    }
    return 1;
}

#endif
