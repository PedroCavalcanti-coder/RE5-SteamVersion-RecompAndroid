/*
 * vk2_quad.h - quads de tela cheia do RE5 feitos por compute (shaders/quad.comp), fora os mips (vk2_mipgen.h).
 * Contas puras, sem GPU (tests/unit/test_vk2_quad.c). RE5VK2_QUAD_COMPUTE: 0 volta aos passes do jogo; 1 (padrão) só converte o
 * que sai idêntico; 2 também converte a luminância quando o filtro de ponto cai na divisa de dois texels (vk2_quad_tie).
 *
 * Quem são, provado no executável, nos arquivos do jogo e na gravação do A54 de 23/12/2026 (work/rodada_a54_1):
 *  - relevo de efeito: FUN_00678230 desenha cada textura effect\rtt\rtXXXX (256x256, 9 níveis) num alvo temporário e a
 *    copia trocando os canais (tXfScreenCopy, PS 14639B32); os mips vêm depois. A fase S801 (parte 3 do benchmark) tem 4
 *    dessas texturas: 8 passes de 256x256 e 16 draws por quadro. S800 e S802 têm 1.
 *  - luminância média: FUN_00487CC0 (uToneMapControl) reduz a cena a 1/4, 64x64, 16x16 e 4x4 (LogScene*). Na gravação a
 *    cadeia roda 2 vezes por quadro em todas as partes: 64, 16 e 4 têm 2 passes a mais que 128, 32, 8, 2 e 1.
 *  - RGBM: uEnvMap reduz a face recém-capturada do cubo de reflexo nível a nível (B0A8DCA8) e a grava (4BF1D23C).
 */
#ifndef RE5VK2_QUAD_H
#define RE5VK2_QUAD_H

#include "vk2_mipgen.h"

enum { VK2_QUAD_COPY = 0, VK2_QUAD_NORMAL, VK2_QUAD_AVG16, VK2_QUAD_LOG4, VK2_QUAD_BOX4, VK2_QUAD_RGBM, VK2_QUAD_MODES };

/* Push constants de shaders/quad.comp: t = por amostra, u do pixel 0, du por pixel, v do pixel 0, dv por pixel. */
typedef struct { float t[4][4]; float texel[2]; int32_t size[2]; float k, lod; int32_t mode; } vk2_quad_push;

typedef struct { uint32_t ps, ndw, vs; int mode; const char *name; } vk2_quad_id;

#define VK2_QUAD_IDS 8
static const vk2_quad_id vk2_quad_ids[VK2_QUAD_IDS] = {
    {0x14639B32u, 67, 0xA3904E47u, VK2_QUAD_NORMAL, "relevo da textura de efeito"},
    {0xC24F92C0u, 637, 0x9570109Du, VK2_QUAD_AVG16, "luminância média 4x4"},
    {0x2E7C75F4u, 237, 0x3154D3B6u, VK2_QUAD_LOG4, "luminância da cena"},
    {0xB0A8DCA8u, 252, 0xA3904E47u, VK2_QUAD_BOX4, "redução do reflexo"},
    {0x4BF1D23Cu, 97, 0xA3904E47u, VK2_QUAD_RGBM, "gravação do reflexo"},
    {0x44BD752Eu, 48, 0xA3904E47u, VK2_QUAD_COPY, "cópia"},
    {0x5B351147u, 48, 0xA3904E47u, VK2_QUAD_COPY, "cópia (filtro)"},
    {0xC9006E7Bu, 48, 0xA3904E47u, VK2_QUAD_COPY, "cópia (ponto)"},
};

/* Posição na tabela, ou -1. */
static inline int vk2_quad_find(uint32_t ps, uint32_t ndw)
{
    for (int i = 0; i < VK2_QUAD_IDS; i++)
        if (vk2_quad_ids[i].ps == ps && vk2_quad_ids[i].ndw == ndw) return i;
    return -1;
}

/* Alvo de um nível só que nasce gravável por compute: os da cadeia de luminância (1/4 da tela até 720p, 64, 16, 4). Os
 * temporários de 256x256 ficam de fora: são desenhados por passe e perderiam a compressão de framebuffer. */
static inline int vk2_quad_target_ok(uint32_t w, uint32_t h) { return (uint64_t)w * h < 65536u; }

/* v = posição de clip x, y e uv por vértice; vsf e psf = constantes do VS e do PS. Preenche t, texel e k; 0 = não é um
 * quad reto do alvo w x h inteiro. O VS 3154D3B6 prende as coordenadas nos cantos: cada amostra é conferida à parte. */
static inline int vk2_quad_taps(int mode, const float (*v)[4], int n, uint32_t w, uint32_t h, const float (*vsf)[4],
                                const float (*psf)[4], vk2_quad_push *p)
{
    const int taps = mode == VK2_QUAD_LOG4 || mode == VK2_QUAD_BOX4 ? 4 : 1;
    if (n < 4 || n > 6) return 0;
    for (int k = 0; k < taps; k++) {
        float q[6][4];
        for (int i = 0; i < n; i++) {
            for (int a = 0; a < 4; a++) q[i][a] = v[i][a];
            if (mode == VK2_QUAD_LOG4) {   /* c0.zw = um texel, c1 e c2 = limites */
                for (int a = 0; a < 2; a++) {
                    float c = v[i][2 + a] + (k >> a & 1 ? vsf[0][2 + a] * 0.5f : 0.0f);
                    if (!(c >= vsf[1][a])) c = vsf[1][a];
                    if (!(c <= vsf[2][a])) c = vsf[2][a];
                    q[i][2 + a] = c;
                }
            } else if (mode == VK2_QUAD_BOX4) {
                q[i][2] += psf[k][0];
                q[i][3] += psf[k][1];
            }
        }
        if (!vk2_mip_quad((const float (*)[4])q, n, w, h, p->t[k])) return 0;
    }
    p->texel[0] = mode == VK2_QUAD_AVG16 ? vsf[0][2] : 0.0f;
    p->texel[1] = mode == VK2_QUAD_AVG16 ? vsf[0][3] : 0.0f;
    p->k = mode == VK2_QUAD_LOG4 || mode == VK2_QUAD_RGBM ? psf[0][0] : 1.0f;
    p->mode = mode;
    p->size[0] = (int32_t)w;
    p->size[1] = (int32_t)h;
    return 1;
}

/* No passe, a GPU escolhe entre o filtro de ampliação e o de redução pela distância entre pixels vizinhos na origem. O
 * compute não tem derivada: 0 = ampliação, 1 = redução, -1 = no limite e os dois filtros são diferentes (não converter). */
static inline float vk2_quad_lod(const float t[4], uint32_t sw, uint32_t sh, int same_filter)
{
    const float a = fabsf(t[1]) * (float)sw, b = fabsf(t[3]) * (float)sh, r = a > b ? a : b;
    if (r > 1.01f) return 1.0f;
    if (r < 0.99f || same_filter) return 0.0f;
    return -1.0f;
}

/* Com filtro de ponto, alguma amostra cai na divisa entre dois texels (redução par com o centro do pixel no meio)? Ali o
 * arredondamento da GPU escolhe o texel, e passe e compute escolhem diferente: medido na RTX 4050 em até 17% dos canais, contra
 * zero diferença em todo o resto. */
static inline int vk2_quad_tie(const vk2_quad_push *p, uint32_t sw, uint32_t sh)
{
    const int taps = p->mode == VK2_QUAD_LOG4 || p->mode == VK2_QUAD_BOX4 ? 4 : 1, sub = p->mode == VK2_QUAD_AVG16 ? 4 : 1;
    for (int k = 0; k < taps; k++)
        for (int a = 0; a < 2; a++)
            for (int s = 0; s < sub; s++) {
                const float n = (float)(a ? sh : sw), o = p->t[k][2 * a] + p->texel[a] * 0.25f * (float)s, st = p->t[k][2 * a + 1];
                for (int32_t i = 0; i < p->size[a]; i++) {
                    const float x = (o + st * (float)i) * n;
                    if (fabsf(x - floorf(x + 0.5f)) < 1.0f / 64.0f) return 1;
                }
            }
    return 0;
}

#endif
