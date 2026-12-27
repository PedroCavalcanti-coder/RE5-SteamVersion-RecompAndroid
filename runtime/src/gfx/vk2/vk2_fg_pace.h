/*
 * vk2_fg_pace.h - ritmo da geração de quadros: quando gerar e quando mostrar. Lógica pura (tests/unit/test_vk2_framegen.c).
 *
 * O jogo entrega o quadro real N. O gerado (entre N-1 e N) vai para a tela na hora e o N meio intervalo depois. O passo de
 * tempo do jogo não muda: só a thread de apresentação espera. Custo inevitável: o N aparece ~meio intervalo mais tarde.
 */
#ifndef RE5VK2_FG_PACE_H
#define RE5VK2_FG_PACE_H

#include <stdint.h>

#define VK2_FG_MIN_NS 4000000ull      /* mais de 250 fps reais: medida sem sentido */
#define VK2_FG_MAX_NS 55000000ull     /* menos de ~18 fps reais: movimento grande demais, o gerado só borra */
#define VK2_FG_GAP_NS 250000000ull    /* parada (carga, pausa): o histórico não vale mais */

/* OK: analisar e gerar. NO_HISTORY: só analisar (faltam quadros). TOO_SLOW/TOO_FAST: nem analisar (custo zero de GPU). */
typedef enum { VK2_FG_OK = 0, VK2_FG_NO_HISTORY, VK2_FG_TOO_SLOW, VK2_FG_TOO_FAST } vk2_fg_why;

typedef struct {
    uint64_t last;       /* hora do último quadro real; 0 = nenhum */
    uint64_t avg;        /* intervalo médio entre quadros reais (média móvel, 1/8) */
    uint32_t streak;     /* quadros seguidos analisados, contando este */
    int off;             /* histerese: 1 = parado por lento/rápido */
} vk2_fg_pace;

static inline void vk2_fg_pace_reset(vk2_fg_pace *p) { p->last = p->avg = 0; p->streak = 0; p->off = 0; }

/* Um quadro real chegou em now. refresh_ns = período da tela (0 = não se sabe). hist = quantos quadros analisados, contando
 * este, o algoritmo precisa para gerar. */
static inline vk2_fg_why vk2_fg_pace_frame(vk2_fg_pace *p, uint64_t now, uint64_t refresh_ns, uint32_t hist)
{
    const uint64_t dt = p->last && now > p->last ? now - p->last : 0;
    if (!p->last || dt > VK2_FG_GAP_NS) {
        vk2_fg_pace_reset(p);
        p->last = now;
        p->streak = 1;
        return VK2_FG_NO_HISTORY;
    }
    p->last = now;
    p->avg = p->avg ? p->avg - p->avg / 8 + dt / 8 : dt;
    /* a tela só mostra os dois se couberem dois períodos no intervalo (com 15% de folga); a histerese evita liga e desliga */
    const uint64_t fast = refresh_ns ? refresh_ns * 2 * 85 / 100 : VK2_FG_MIN_NS, slow = VK2_FG_MAX_NS;
    const uint64_t lo = p->off ? fast + fast / 16 : fast, hi = p->off ? slow - slow / 8 : slow;
    if (p->avg < lo || p->avg > hi) {
        p->off = 1;
        p->streak = 0;
        return p->avg < lo ? VK2_FG_TOO_FAST : VK2_FG_TOO_SLOW;
    }
    p->off = 0;
    if (p->streak < 0xFFFFFFFFu) p->streak++;
    return p->streak >= hist ? VK2_FG_OK : VK2_FG_NO_HISTORY;
}

/* Espera entre o gerado e o real: meio intervalo médio. */
static inline uint64_t vk2_fg_pace_hold(const vk2_fg_pace *p)
{
    return (p->avg > VK2_FG_MAX_NS ? VK2_FG_MAX_NS : p->avg) / 2;
}

/* Fluxo automático: movimento calculado em ~270 linhas, seja qual for a resolução (360p -> 0,75; 720p -> 0,375). */
static inline float vk2_fg_auto_flow(uint32_t h)
{
    const float f = h ? 270.0f / (float)h : 1.0f;
    return f > 1.0f ? 1.0f : f < 0.25f ? 0.25f : f;
}

/* Quantos quadros podem esperar na fila de apresentação sem que o vkAcquireNextImageKHR possa travar para sempre: cada quadro
 * segura 2 imagens e o jogo pede mais 2 (a última com 1 já na mão). 0 = nem o gerado cabe. */
static inline int vk2_fg_queue_depth(uint32_t images, uint32_t min_images)
{
    const uint32_t spare = images > min_images ? images - min_images : 0;   /* seguradas ao pedir mais uma */
    return spare >= 3 ? 2 : spare >= 1 ? 1 : 0;
}

/* A hora de mostrar o real: hold depois do gerado. behind = o quadro seguinte já saiu da GPU e espera na fila: a espera cai pela
 * metade até a fila esvaziar, em vez de empurrar todos os seguintes. */
static inline uint64_t vk2_fg_pace_real_at(uint64_t gen_shown, uint64_t hold, int behind) { return gen_shown + (behind ? hold / 2 : hold); }

#endif
