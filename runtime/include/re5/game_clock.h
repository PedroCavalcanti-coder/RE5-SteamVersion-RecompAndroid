/*
 * game_clock.h - o objeto de tempo do RE5 (ponteiro em 0x012340A4): teto de fps e conferência da velocidade do jogo.
 *
 * +0x38 base (30), +0x3C teto de fps, +0x68 passo do quadro em unidades de 1/base s, já vezes a escala em +0x74
 * (câmera lenta do próprio jogo). As opções 30/60/variável (0x0077E990) só trocam o teto: 30, 60 ou 120; o passo é sempre
 * o tempo medido (0x00426E60). Ou seja: soma dos passos / 30 / escala = segundos reais. Se passar disso, o jogo está acelerado.
 */
#ifndef RE5_GAME_CLOCK_H
#define RE5_GAME_CLOCK_H

#include <stdint.h>

/* Teto a gravar no lugar do atual; 0 = deixa. Só o 120 do modo variável é trocado, toda vez que o jogo o regrava. */
static inline float re5_game_cap_fix(float cur, float want)
{
    return cur == 120.0f && want != 120.0f ? want : 0.0f;
}

typedef struct { uint64_t t0; double game_s; uint32_t frames; } re5_game_speed;

/* Um quadro. Devolve 1 ao fechar uma janela de win_ns, com a velocidade em *ratio (1 = tempo real). */
static inline int re5_game_speed_frame(re5_game_speed *s, uint64_t now_ns, float base, float step, float scale, uint64_t win_ns, double *ratio)
{
    if (!s->t0 || !(base > 0.0f) || !(scale > 0.0f)) {
        s->t0 = now_ns;
        s->game_s = 0.0;
        s->frames = 0;
        return 0;
    }
    s->game_s += (double)step / (double)scale / (double)base;
    s->frames++;
    if (now_ns - s->t0 < win_ns) return 0;
    *ratio = s->game_s / ((double)(now_ns - s->t0) * 1e-9);
    s->t0 = now_ns;
    s->game_s = 0.0;
    s->frames = 0;
    return 1;
}

#endif
