/*
 * vk2_passopt.h - economia de passes de render no vk2: contas puras, sem GPU (tests/unit/test_vk2_passopt.c).
 *
 * 1) Barreira adiantada (RE5VK2_EAGER_BARRIER). Um draw que amostra uma textura escrita antes precisa de barreira, e
 *    barreira de imagem é proibida dentro do passe: o passe da cena fechava no meio ("divisao:textura_recem_desenhada")
 *    e reabria, gravando e recarregando o alvo inteiro. Mas nada escreve numa textura com o passe da cena aberto: a
 *    escrita veio SEMPRE antes de ele abrir, então a barreira cabia na abertura. A tabela guarda os pares (alvos do
 *    passe, textura) que já dividiram um passe; ao abrir um passe com os mesmos alvos, a barreira sai antes.
 *    Errar a previsão só custa uma barreira: o caminho antigo continua conferindo tudo a cada draw.
 *
 * 2) Clear guardado (RE5VK2_CLEAR_PARK). Clear do alvo inteiro seguido de troca de alvo abria um passe só para limpar.
 *    O Clear fica guardado por sub-recurso e vira loadOp CLEAR do próximo passe que usar o alvo. Se antes disso alguém
 *    ler o alvo, vk2_img_transition o executa na hora (vkCmdClear*Image).
 */
#ifndef RE5VK2_PASSOPT_H
#define RE5VK2_PASSOPT_H

#include <stdint.h>
#include <string.h>

/* ---- 1) pares (alvos do passe, textura) ---- */

#define VK2_LATE_MAX 64

typedef struct {
    uint64_t rt, ds;       /* vk_image.id do RT0 e da profundidade (0 = nenhum) */
    uint32_t sub;          /* camada << 16 | nível do RT0 */
    void *im;              /* a textura amostrada */
} vk2_late;

typedef struct {
    vk2_late e[VK2_LATE_MAX];
    uint32_t n, next;      /* next: posição que sai quando a tabela enche */
} vk2_late_tab;

/* Devolve 1 se o par é novo. */
static inline int vk2_late_learn(vk2_late_tab *t, uint64_t rt, uint32_t sub, uint64_t ds, void *im)
{
    for (uint32_t i = 0; i < t->n; i++)
        if (t->e[i].im == im && t->e[i].rt == rt && t->e[i].sub == sub && t->e[i].ds == ds) return 0;
    uint32_t k = t->n < VK2_LATE_MAX ? t->n++ : t->next++ % VK2_LATE_MAX;
    t->e[k] = (vk2_late){rt, ds, sub, im};
    return 1;
}

/* Próxima textura prevista para o passe a partir de *it (começa em 0); NULL no fim. */
static inline void *vk2_late_next(const vk2_late_tab *t, uint32_t *it, uint64_t rt, uint32_t sub, uint64_t ds)
{
    while (*it < t->n) {
        const vk2_late *e = &t->e[(*it)++];
        if (e->rt == rt && e->sub == sub && e->ds == ds) return e->im;
    }
    return NULL;
}

/* A imagem vai ser destruída: esquece os pares dela. */
static inline void vk2_late_forget(vk2_late_tab *t, const void *im)
{
    for (uint32_t i = 0; i < t->n;) {
        if (t->e[i].im == im) t->e[i] = t->e[--t->n];
        else i++;
    }
}

/* ---- 2) Clears guardados ---- */

#define VK2_PARK_MAX 16
enum { VK2_PARK_COLOR = 1, VK2_PARK_DEPTH = 2, VK2_PARK_STENCIL = 4 };

typedef struct {
    void *im;
    uint32_t layer, level;
    uint32_t asp;          /* VK2_PARK_* */
    float color[4], z;
    uint32_t stencil;
} vk2_parked;

typedef struct {
    vk2_parked e[VK2_PARK_MAX];
    uint32_t n;
} vk2_park_tab;

static inline vk2_parked *vk2_park_find(vk2_park_tab *t, const void *im, uint32_t layer, uint32_t level)
{
    for (uint32_t i = 0; i < t->n; i++)
        if (t->e[i].im == im && t->e[i].layer == layer && t->e[i].level == level) return &t->e[i];
    return NULL;
}

/* Guarda c. O Clear mais novo vence nos aspectos que ele limpa; os outros guardados continuam. Devolve quantos aspectos
 * guardados foram substituídos (Clear morto: ninguém leu), ou -1 se a tabela está cheia. */
static inline int vk2_park_put(vk2_park_tab *t, const vk2_parked *c)
{
    vk2_parked *p = vk2_park_find(t, c->im, c->layer, c->level);
    if (!p) {
        if (t->n == VK2_PARK_MAX) return -1;
        t->e[t->n++] = *c;
        return 0;
    }
    const uint32_t both = p->asp & c->asp;
    if (c->asp & VK2_PARK_COLOR) memcpy(p->color, c->color, sizeof p->color);
    if (c->asp & VK2_PARK_DEPTH) p->z = c->z;
    if (c->asp & VK2_PARK_STENCIL) p->stencil = c->stencil;
    p->asp |= c->asp;
    return (int)((both & 1u) + (both >> 1 & 1u) + (both >> 2 & 1u));
}

/* Tira o Clear guardado do sub-recurso; devolve 1 (e *out) se havia. */
static inline int vk2_park_take(vk2_park_tab *t, const void *im, uint32_t layer, uint32_t level, vk2_parked *out)
{
    vk2_parked *p = vk2_park_find(t, im, layer, level);
    if (!p) return 0;
    if (out) *out = *p;
    *p = t->e[--t->n];
    return 1;
}

/* Tira um Clear guardado de qualquer sub-recurso do intervalo; devolve 1 (e *out) se havia. Chamar até dar 0. */
static inline int vk2_park_take_range(vk2_park_tab *t, const void *im, uint32_t layer, uint32_t layers, uint32_t level,
                                      uint32_t levels, vk2_parked *out)
{
    for (uint32_t i = 0; i < t->n; i++) {
        vk2_parked *p = &t->e[i];
        if (p->im != im || p->layer - layer >= layers || p->level - level >= levels) continue;
        *out = *p;
        *p = t->e[--t->n];
        return 1;
    }
    return 0;
}

/* A imagem vai ser destruída: os Clears dela não têm mais leitor. */
static inline void vk2_park_forget(vk2_park_tab *t, const void *im)
{
    for (uint32_t i = 0; i < t->n;) {
        if (t->e[i].im == im) t->e[i] = t->e[--t->n];
        else i++;
    }
}

#endif /* RE5VK2_PASSOPT_H */
