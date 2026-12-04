/*
 * vk2_fsr_math.h - parte pura (sem Vulkan) do FSR 1.0 do vk2: opções (RE5VK2_FSR*), retângulo de
 * destino (letterbox), constantes do EASU/RCAS e escala -> resolução interna. Testado em
 * tests/unit/test_vk2_fsr.c; o desenho em si está em vk2_fsr.c.
 *
 * O FSR 1.0 (AMD FidelityFX Super Resolution, MIT) é espacial: o jogo continua desenhando no
 * tamanho que pediu (D3D9 Reset/CreateDevice) e o Present reescala o back buffer para a imagem
 * da swapchain com o EASU (upscale) e, se a nitidez for > 0, o RCAS (nitidez). Aviso de licença:
 * THIRD_PARTY_NOTICES.txt (scripts/gen_notices.py).
 */
#ifndef RE5VK2_FSR_MATH_H
#define RE5VK2_FSR_MATH_H

#include <stdint.h>

typedef struct {
    int enabled;     /* RE5VK2_FSR=1 (padrão 0: o blit de sempre, caminho intacto) */
    float sharp;     /* RE5VK2_FSR_SHARP 0..1 (0 = sem RCAS). Padrão 0,6 */
    float scale;     /* RE5VK2_FSR_SCALE 0,25..1: fração da saída em que o jogo desenha (0 = não informada) */
    int fill;        /* RE5VK2_FSR_FILL=1: estica até preencher a tela; padrão 0 = mantém a proporção (barras) */
} vk2_fsr_opts;

#define VK2_FSR_SHARP_DEFAULT 0.6f
#define VK2_FSR_SCALE_MIN 0.25f

/* Lê as quatro variáveis (NULL = ausente). Valores inválidos viram o padrão; sharp e scale são limitados. */
void vk2_fsr_parse_opts(const char *fsr, const char *sharp, const char *scale, const char *fill, vk2_fsr_opts *o);
/* As opções do processo (getenv uma vez, na primeira chamada). */
const vk2_fsr_opts *vk2_fsr_options(void);

typedef struct {
    int32_t x, y;
    uint32_t w, h;
} vk2_fsr_rect;

/* Onde a imagem src_w x src_h cai numa saída dst_w x dst_h: fill = a saída inteira; senão, o maior retângulo
 * com a proporção da origem, centralizado (barras pretas nas sobras). */
vk2_fsr_rect vk2_fsr_fit(uint32_t src_w, uint32_t src_h, uint32_t dst_w, uint32_t dst_h, int fill);

/* O quadro precisa do FSR? Não, quando a origem já tem o tamanho do destino (nada a reescalar). */
int vk2_fsr_needed(uint32_t src_w, uint32_t src_h, const vk2_fsr_rect *r);

/* Constantes do EASU (4 x vec4, na ordem do FsrEasuCon da AMD; con3.zw = origem do retângulo de saída, que o
 * shader subtrai de gl_FragCoord). */
void vk2_fsr_easu_const(float out[16], uint32_t src_w, uint32_t src_h, const vk2_fsr_rect *r);

/* Atenuação do RCAS (exp2(-paradas)) para a nitidez 0..1: 1 -> 0 paradas (mais nítido), 0,6 -> 0,8, 0 -> 2 (e o
 * RCAS nem roda: vk2_fsr_rcas_on). */
float vk2_fsr_rcas_atten(float sharp);
int vk2_fsr_rcas_on(float sharp);

/* Resolução em que o jogo deve desenhar para a escala dada (fração da saída): altura = escala * altura da tela,
 * largura na proporção aspect_w:aspect_h, ambas pares e >= 2. O launcher Android usa a mesma conta (Java). */
void vk2_fsr_internal_res(uint32_t screen_w, uint32_t screen_h, float scale, uint32_t aspect_w, uint32_t aspect_h,
                          uint32_t *out_w, uint32_t *out_h);

#endif
