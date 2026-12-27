/* vk2_fg_dxbc.c - ver vk2_fg_dxbc.h. Registradores viram variáveis vec4 de float na função; o driver promove a SSA. */
#include "vk2_fg_dxbc.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t *w; size_t n, cap; } buf;
enum { T_F, T_U };          /* tipo pedido de um operando */
#define MAX_TEMPS 256
#define MAX_RES 16
#define MAX_CONST 8192
#define MAX_IF 32
#define MAX_SPLIT 8

typedef struct { int type, ncomp, sel, mask, neg, abs, minp, nidx; int swz[4]; uint32_t idx[3], imm[4]; } opnd;

typedef struct {
    jmp_buf fail;
    char *err;
    size_t errsz;
    const uint32_t *t;                 /* tokens do SHEX */
    uint32_t nt, at;                   /* at: posição da instrução corrente */
    int relaxed;
    uint32_t id, uav_fmt;
    buf deco, glob, vars, body;
    uint32_t t_void, t_bool, t_f[5], t_u[5], t_b[5], t_img, t_simg, t_samp, t_uav;   /* [n] = vetor de n (1 = escalar) */
    uint32_t p_ff4, p_uf4, p_wu, glsl;
    uint32_t temp[MAX_TEMPS], ntemp, cb, samp[MAX_RES], srv[MAX_RES], uav[MAX_RES], in[3], tgsm, tgsm_stride;
    struct { uint32_t type, v, id; } k[MAX_CONST];
    uint32_t nk;
    struct { uint32_t els, merge; int has_else; } ifs[MAX_IF];
    int nif, done;
    uint32_t split, copy;              /* threads do D3D por invocação, e qual está sendo escrita */
    uint32_t sin[MAX_SPLIT][3];        /* com split > 1: vThreadID, grupo e vThreadIDInGroup de cada uma */
    vk2_fg_refl r;
} cx;

static void die(cx *c, const char *f, ...)
{
    va_list ap;
    int k = snprintf(c->err, c->errsz, "DXBC, token %u: ", (unsigned)c->at);
    va_start(ap, f);
    if (k >= 0 && (size_t)k < c->errsz) vsnprintf(c->err + k, c->errsz - (size_t)k, f, ap);
    va_end(ap);
    longjmp(c->fail, 1);
}

static void put(cx *c, buf *b, uint32_t w)
{
    if (b->n == b->cap) {
        const size_t cap = b->cap ? b->cap * 2 : 1024;
        uint32_t *p = realloc(b->w, cap * sizeof *p);
        if (!p) die(c, "sem memória");
        b->w = p;
        b->cap = cap;
    }
    b->w[b->n++] = w;
}

static void ops(cx *c, buf *b, uint32_t op, uint32_t n, const uint32_t *a)
{
    put(c, b, (n + 1u) << 16 | op);
    for (uint32_t i = 0; i < n; i++) put(c, b, a[i]);
}
#define EMIT(b, op, ...)                                                                                           \
    do {                                                                                                           \
        const uint32_t a_[] = {__VA_ARGS__};                                                                       \
        ops(c, &c->b, op, (uint32_t)(sizeof a_ / sizeof *a_), a_);                                                 \
    } while (0)

static uint32_t nid(cx *c) { return c->id++; }

static void relax(cx *c, uint32_t id, int minp)
{
    if (minp && c->relaxed) EMIT(deco, 71, id, 0u);
}

/* result = op type operandos... no corpo */
static uint32_t res(cx *c, uint32_t op, uint32_t type, int minp, uint32_t n, const uint32_t *a)
{
    const uint32_t r = nid(c);
    put(c, &c->body, (n + 3u) << 16 | op);
    put(c, &c->body, type);
    put(c, &c->body, r);
    for (uint32_t i = 0; i < n; i++) put(c, &c->body, a[i]);
    relax(c, r, minp);
    return r;
}
#define R(op, type, minp, ...) res(c, op, type, minp, (uint32_t)(sizeof((uint32_t[]){__VA_ARGS__}) / 4), (const uint32_t[]){__VA_ARGS__})

static uint32_t konst(cx *c, int type, uint32_t v)
{
    for (uint32_t i = 0; i < c->nk; i++)
        if (c->k[i].type == (uint32_t)type && c->k[i].v == v) return c->k[i].id;
    if (c->nk == MAX_CONST) die(c, "constantes demais");
    const uint32_t r = nid(c);
    EMIT(glob, 43, type == T_F ? c->t_f[1] : c->t_u[1], r, v);
    c->k[c->nk].type = (uint32_t)type;
    c->k[c->nk].v = v;
    c->k[c->nk++].id = r;
    return r;
}

static uint32_t splat(cx *c, int type, uint32_t v, int n)
{
    const uint32_t k = konst(c, type, v), a[4] = {k, k, k, k};
    return n == 1 ? k : res(c, 80, type == T_F ? c->t_f[n] : c->t_u[n], 0, (uint32_t)n, a);
}

/* ---- operandos ---- */

static uint32_t tok(cx *c, uint32_t *p, uint32_t end)
{
    if (*p >= end) die(c, "operando cortado");
    return c->t[(*p)++];
}

static opnd operand(cx *c, uint32_t *p, uint32_t end)
{
    opnd o;
    memset(&o, 0, sizeof o);
    uint32_t w = tok(c, p, end);
    o.ncomp = (int[]){0, 1, 4, -1}[w & 3];
    o.sel = (int)(w >> 2 & 3);
    o.type = (int)(w >> 12 & 0xFF);
    o.nidx = (int)(w >> 20 & 3);
    if (o.ncomp < 0) die(c, "operando de N componentes");
    o.mask = o.ncomp == 4 && o.sel == 0 ? (int)(w >> 4 & 15) : 1;
    for (int i = 0; i < 4; i++)
        o.swz[i] = o.ncomp != 4 ? 0 : o.sel == 1 ? (int)(w >> (4 + 2 * i) & 3) : o.sel == 2 ? (int)(w >> 4 & 3) : i;
    for (uint32_t x = w; x >> 31;) {
        x = tok(c, p, end);
        if ((x & 63) != 1) die(c, "extensão de operando %u", (unsigned)(x & 63));
        o.neg = (int)(x >> 6 & 1);
        o.abs = (int)(x >> 7 & 1);
        o.minp = (int)(x >> 14 & 7);
    }
    if (o.type == 4) {
        for (int i = 0; i < (o.ncomp == 4 ? 4 : 1); i++) o.imm[i] = tok(c, p, end);
        if (o.ncomp == 1) o.imm[1] = o.imm[2] = o.imm[3] = o.imm[0];
        if (o.ncomp == 4) for (int i = 0; i < 4; i++) o.swz[i] = i;
        return o;
    }
    for (int i = 0; i < o.nidx; i++) {
        if ((w >> (22 + 3 * i) & 7) != 0) die(c, "índice dinâmico em operando do tipo %d", o.type);
        o.idx[i] = tok(c, p, end);
    }
    return o;
}

static uint32_t reg(cx *c, const opnd *o)
{
    if (o->type != 0 || o->idx[0] >= c->ntemp) die(c, "registrador do tipo %d, número %u", o->type, (unsigned)o->idx[0]);
    return c->temp[c->copy * c->ntemp + o->idx[0]];
}

/* n componentes (comps[i] = componente do destino) do operando, no tipo pedido, com os modificadores */
static uint32_t src(cx *c, const opnd *o, const int *comps, int n, int type)
{
    const uint32_t *tv = type == T_F ? c->t_f : c->t_u;
    uint32_t v, sw[6];
    int have = T_F;
    if (o->type == 4) {
        uint32_t k[4];
        for (int i = 0; i < n; i++) k[i] = konst(c, type, o->imm[comps[i]]);
        v = n == 1 ? k[0] : res(c, 80, tv[n], 0, (uint32_t)n, k);
    } else {
        int width = 4;
        if (o->type == 0) {
            v = R(61, c->t_f[4], 0, reg(c, o));
        } else if (o->type == 8) {
            if (o->nidx != 2 || !c->cb || o->idx[1] >= c->r.cb_regs) die(c, "cb%u[%u]", (unsigned)o->idx[0], (unsigned)o->idx[1]);
            v = R(65, c->p_uf4, 0, c->cb, konst(c, T_U, 0), konst(c, T_U, o->idx[1]));
            v = R(61, c->t_f[4], 0, v);
        } else if (o->type >= 32 && o->type <= 34 && c->in[o->type - 32]) {
            v = c->split > 1 ? c->sin[c->copy][o->type - 32] : R(61, c->t_u[3], 0, c->in[o->type - 32]);
            have = T_U;
            width = 3;
        } else {
            die(c, "fonte do tipo %d", o->type);
            return 0;
        }
        const uint32_t *hv = have == T_F ? c->t_f : c->t_u;
        const int mp = have == T_F && o->minp == 1 && type == T_F;
        sw[0] = sw[1] = v;
        for (int i = 0; i < n; i++) {
            const int k = o->swz[comps[i]];
            sw[2 + i] = (uint32_t)(k < width ? k : width - 1);   /* .w de vThreadID não existe */
        }
        if (n == 1) v = R(81, hv[1], mp, v, sw[2]);
        else v = res(c, 79, hv[n], mp, (uint32_t)n + 2u, sw);
        if (have != type) v = R(124, tv[n], 0, v);
    }
    if (type == T_F) {
        const int mp = o->minp == 1;
        if (o->abs) v = R(12, tv[n], mp, c->glsl, 4u, v);
        if (o->neg) v = R(127, tv[n], mp, v);
    } else {
        if (o->abs) die(c, "|x| em inteiro");
        if (o->neg) v = R(126, tv[n], 0, v);
    }
    return v;
}

static int comps_of(int mask, int *comps)
{
    int n = 0;
    for (int i = 0; i < 4; i++) if (mask >> i & 1) comps[n++] = i;
    return n;
}

static void dst(cx *c, const opnd *o, uint32_t v, int type, int sat)
{
    int comps[4];
    const int n = comps_of(o->mask, comps);
    if (o->type == 13) return;   /* null */
    const uint32_t var = reg(c, o);
    if (type == T_U) {
        if (sat) die(c, "saturate em inteiro");
        v = R(124, c->t_f[n], 0, v);
    } else if (sat) {
        v = R(12, c->t_f[n], o->minp == 1, c->glsl, 81u, v, splat(c, T_F, 0, n), splat(c, T_F, 0x3F800000u, n));
    }
    if (n < 4) {
        const uint32_t old = R(61, c->t_f[4], 0, var);
        if (n == 1) {
            v = R(82, c->t_f[4], 0, v, old, (uint32_t)comps[0]);
        } else {
            uint32_t a[6] = {old, v, 0, 1, 2, 3};
            for (int i = 0; i < n; i++) a[2 + comps[i]] = 4u + (uint32_t)i;
            v = res(c, 79, c->t_f[4], 0, 6, a);
        }
    }
    EMIT(body, 62, var, v);
}

/* ---- declarações ---- */

static uint32_t global(cx *c, uint32_t storage, uint32_t type)
{
    const uint32_t p = nid(c), v = nid(c);
    EMIT(glob, 32, p, storage, type);
    EMIT(glob, 59, p, v, storage);
    return v;
}

static void bind(cx *c, uint32_t v, uint32_t binding)
{
    EMIT(deco, 71, v, 34u, 0u);
    EMIT(deco, 71, v, 33u, binding);
}

static int is_decl(uint32_t op) { return (op >= 88 && op <= 106) || (op >= 143 && op <= 162); }

static void slot(cx *c, const opnd *o, uint32_t *tab, uint8_t *count, const char *what)
{
    if (o->nidx != 1 || o->idx[0] >= MAX_RES || (tab && tab[o->idx[0]])) die(c, "declaração de %s %u", what, (unsigned)o->idx[0]);
    if (o->idx[0] + 1u > *count) *count = (uint8_t)(o->idx[0] + 1u);
}

static void declare(cx *c, uint32_t w, uint32_t p, uint32_t end, int make)
{
    const uint32_t op = w & 0x7FF;
    if (op == 106) return;   /* dcl_globalFlags */
    if (op == 104) {
        c->ntemp = tok(c, &p, end);
        if ((uint64_t)c->ntemp * c->split > MAX_TEMPS) die(c, "%u registradores", (unsigned)c->ntemp);
        if (make) for (uint32_t i = 0; i < c->ntemp * c->split; i++) {
            c->temp[i] = nid(c);
            EMIT(vars, 59, c->p_ff4, c->temp[i], 7u);
        }
        return;
    }
    if (op == 155) {
        for (int i = 0; i < 3; i++) c->r.tg[i] = (uint16_t)tok(c, &p, end);
        return;
    }
    const opnd o = operand(c, &p, end);
    if (op == 89) {
        if (o.nidx != 2 || o.idx[0] || (w >> 11 & 1)) die(c, "cbuffer cb%u (só cb0 com índice fixo)", (unsigned)o.idx[0]);
        c->r.cb = 1;
        c->r.cb_regs = (uint16_t)o.idx[1];
        if (!make) return;
        const uint32_t arr = nid(c), st = nid(c);
        EMIT(glob, 28, arr, c->t_f[4], konst(c, T_U, o.idx[1]));
        EMIT(glob, 30, st, arr);
        EMIT(deco, 71, arr, 6u, 16u);
        EMIT(deco, 72, st, 0u, 35u, 0u);
        EMIT(deco, 71, st, 2u);
        c->cb = global(c, 2, st);
        bind(c, c->cb, VK2_FG_B_CB);
    } else if (op == 90) {
        slot(c, &o, make ? c->samp : NULL, &c->r.samp, "sampler");
        if (make) bind(c, c->samp[o.idx[0]] = global(c, 0, c->t_samp), VK2_FG_B_SAMP + o.idx[0]);
    } else if (op == 88 || op == 156) {
        if ((w >> 11 & 31) != 3 || tok(c, &p, end) != 0x5555u) die(c, "recurso que não é textura 2D de float");
        if (op == 88) {
            slot(c, &o, make ? c->srv : NULL, &c->r.srv, "textura");
            if (make) bind(c, c->srv[o.idx[0]] = global(c, 0, c->t_img), VK2_FG_B_SRV + o.idx[0]);
        } else {
            slot(c, &o, make ? c->uav : NULL, &c->r.uav, "imagem de escrita");
            if (!make) return;
            const uint32_t v = global(c, 0, c->t_uav);
            bind(c, v, VK2_FG_B_UAV + o.idx[0]);
            EMIT(deco, 71, v, 25u);   /* NonReadable */
            c->uav[o.idx[0]] = v;
        }
    } else if (op == 95) {
        if (o.type < 32 || o.type > 34) die(c, "entrada do tipo %d", o.type);
        if (make && !c->in[o.type - 32]) {
            static const uint32_t builtin[3] = {28, 26, 27};   /* GlobalInvocationId, WorkgroupId, LocalInvocationId */
            const uint32_t v = c->in[o.type - 32] = global(c, 1, c->t_u[3]);
            EMIT(deco, 71, v, 11u, builtin[o.type - 32]);
        }
    } else if (op == 160) {
        const uint32_t stride = tok(c, &p, end), count = tok(c, &p, end);
        if (o.idx[0] || c->tgsm || !stride || stride % 4 || !count || (uint64_t)stride * count > 32768u) die(c, "memória de grupo g%u", (unsigned)o.idx[0]);
        c->tgsm_stride = stride;
        if (!make) return;
        const uint32_t arr = nid(c);
        EMIT(glob, 28, arr, c->t_u[1], konst(c, T_U, stride / 4u * count));
        c->tgsm = global(c, 4, arr);
    } else {
        die(c, "declaração %u sem tradução", (unsigned)op);
    }
}

/* ---- instruções ---- */

static uint32_t tgsm_at(cx *c, uint32_t idx, uint32_t off, uint32_t comp)
{
    uint32_t e = R(132, c->t_u[1], 0, idx, konst(c, T_U, c->tgsm_stride / 4u));
    e = R(128, c->t_u[1], 0, e, R(194, c->t_u[1], 0, off, konst(c, T_U, 2)));
    if (comp) e = R(128, c->t_u[1], 0, e, konst(c, T_U, comp));
    return R(65, c->p_wu, 0, c->tgsm, e);
}

static uint32_t mask_of(cx *c, uint32_t b, int n)   /* bool -> 0xFFFFFFFF / 0 */
{
    return R(169, c->t_u[n], 0, b, splat(c, T_U, 0xFFFFFFFFu, n), splat(c, T_U, 0, n));
}

static void instr(cx *c, uint32_t w, uint32_t p, uint32_t end)
{
    const uint32_t op = w & 0x7FF;
    const int sat = (int)(w >> 13 & 1);
    static const int id4[4] = {0, 1, 2, 3};
    int off[2] = {0, 0}, has_off = 0, cm[4];
    for (uint32_t x = w; x >> 31;) {
        x = tok(c, &p, end);
        const uint32_t kind = x & 63;
        if (kind == 1) {
            off[0] = (int)(x >> 9 & 15);
            off[1] = (int)(x >> 13 & 15);
            for (int i = 0; i < 2; i++) if (off[i] > 7) off[i] -= 16;
            has_off = off[0] || off[1];
        } else if (kind != 2 && kind != 3) {
            die(c, "extensão de instrução %u", (unsigned)kind);
        }
    }
    if (c->done) die(c, "código depois do ret");
    c->r.instr++;
    switch (op) {
    case 62:
        if (c->nif) die(c, "ret dentro de um if");
        EMIT(body, 249, c->ifs[0].merge);   /* salto para o bloco de saída */
        c->done = 1;
        return;
    case 31: {
        if (c->nif + 1 >= MAX_IF) die(c, "ifs aninhados demais");
        const opnd a = operand(c, &p, end);
        const uint32_t v = src(c, &a, id4, 1, T_U), yes = nid(c), els = nid(c), mrg = nid(c);
        const uint32_t b = R((w >> 18 & 1) ? 171 : 170, c->t_bool, 0, v, konst(c, T_U, 0));
        EMIT(body, 247, mrg, 0u);
        EMIT(body, 250, b, yes, els);
        EMIT(body, 248, yes);
        c->nif++;
        c->ifs[c->nif].els = els;
        c->ifs[c->nif].merge = mrg;
        c->ifs[c->nif].has_else = 0;
        return;
    }
    case 18:
    case 21:
        if (!c->nif || (op == 18 && c->ifs[c->nif].has_else)) die(c, "else/endif sem if");
        EMIT(body, 249, c->ifs[c->nif].merge);
        if (!c->ifs[c->nif].has_else) EMIT(body, 248, c->ifs[c->nif].els);
        if (op == 18) { c->ifs[c->nif].has_else = 1; return; }
        if (!c->ifs[c->nif].has_else) EMIT(body, 249, c->ifs[c->nif].merge);
        EMIT(body, 248, c->ifs[c->nif].merge);
        c->nif--;
        return;
    case 190: {
        const uint32_t f = w >> 11 & 15, wg = konst(c, T_U, 2);
        if (f & ~3u) die(c, "sync com memória de imagem");
        if (c->nif && c->split > 1) die(c, "barreira dentro de um if num grupo dividido");
        const uint32_t sem = konst(c, T_U, (f & 2) ? 0x108u : 0u);
        if (f & 1) EMIT(body, 224, wg, wg, sem);
        else EMIT(body, 225, wg, sem);
        return;
    }
    default: break;
    }

    opnd d = operand(c, &p, end);
    const int n = comps_of(d.mask, cm);
    const int mp = d.minp == 1;
    if (op == 164) {   /* store_uav_typed: imagem, coordenada, valor */
        const opnd xy = operand(c, &p, end), v = operand(c, &p, end);
        if (d.type != 30 || d.idx[0] >= MAX_RES || !c->uav[d.idx[0]]) die(c, "store_uav_typed fora de uma imagem");
        const uint32_t img = R(61, c->t_uav, 0, c->uav[d.idx[0]]), at = src(c, &xy, id4, 2, T_U), val = src(c, &v, id4, 4, T_F);
        EMIT(body, 99, img, at, val);
        return;
    }
    if (op == 168) {   /* store_structured: g0, índice, bytes, valor */
        const opnd i = operand(c, &p, end), b = operand(c, &p, end), v = operand(c, &p, end);
        if (d.type != 31 || !c->tgsm) die(c, "store_structured fora da memória de grupo");
        const uint32_t ix = src(c, &i, id4, 1, T_U), by = src(c, &b, id4, 1, T_U);
        for (int k = 0; k < n; k++) {
            const uint32_t val = src(c, &v, &cm[k], 1, T_U);
            EMIT(body, 62, tgsm_at(c, ix, by, (uint32_t)cm[k]), val);
        }
        return;
    }
    if (op == 167) {   /* ld_structured */
        const opnd i = operand(c, &p, end), b = operand(c, &p, end), v = operand(c, &p, end);
        if (v.type != 31 || !c->tgsm) die(c, "ld_structured fora da memória de grupo");
        const uint32_t ix = src(c, &i, id4, 1, T_U), by = src(c, &b, id4, 1, T_U);
        uint32_t e[4];
        for (int k = 0; k < n; k++) e[k] = R(61, c->t_u[1], 0, tgsm_at(c, ix, by, (uint32_t)v.swz[cm[k]]));
        dst(c, &d, n == 1 ? e[0] : res(c, 80, c->t_u[n], 0, (uint32_t)n, e), T_U, 0);
        return;
    }
    if (op == 72) {   /* sample_l: coordenada, textura, sampler, lod */
        const opnd xy = operand(c, &p, end), t = operand(c, &p, end), s = operand(c, &p, end), l = operand(c, &p, end);
        if (t.type != 7 || s.type != 6 || t.idx[0] >= MAX_RES || s.idx[0] >= MAX_RES || !c->srv[t.idx[0]] || !c->samp[s.idx[0]])
            die(c, "sample_l sem textura ou sampler declarado");
        const uint32_t im = R(61, c->t_img, 0, c->srv[t.idx[0]]), sm = R(61, c->t_samp, 0, c->samp[s.idx[0]]);
        const uint32_t si = R(86, c->t_simg, 0, im, sm);
        const uint32_t uv = src(c, &xy, id4, 2, T_F), lod = src(c, &l, id4, 1, T_F);
        uint32_t v;
        if (has_off) {
            const uint32_t kx = konst(c, T_U, (uint32_t)off[0]), ky = konst(c, T_U, (uint32_t)off[1]), o2 = nid(c);
            EMIT(glob, 44, c->t_u[2], o2, kx, ky);
            v = R(88, c->t_f[4], mp, si, uv, 0xAu, lod, o2);
        } else {
            v = R(88, c->t_f[4], mp, si, uv, 0x2u, lod);
        }
        if (n == 1) {
            v = R(81, c->t_f[1], mp, v, (uint32_t)t.swz[cm[0]]);
        } else {
            uint32_t a[6] = {v, v};
            for (int k = 0; k < n; k++) a[2 + k] = (uint32_t)t.swz[cm[k]];
            v = res(c, 79, c->t_f[n], mp, (uint32_t)n + 2u, a);
        }
        dst(c, &d, v, T_F, sat);
        return;
    }
    if (op == 61) {   /* resinfo: lod, recurso -> largura, altura, 0, níveis */
        const opnd l = operand(c, &p, end), t = operand(c, &p, end);
        const uint32_t kind = w >> 11 & 3;
        uint32_t sz, lv;
        if (t.type == 7 && t.idx[0] < MAX_RES && c->srv[t.idx[0]]) {
            const uint32_t im = R(61, c->t_img, 0, c->srv[t.idx[0]]);
            sz = R(103, c->t_u[2], 0, im, src(c, &l, id4, 1, T_U));
            lv = R(106, c->t_u[1], 0, im);
        } else if (t.type == 30 && t.idx[0] < MAX_RES && c->uav[t.idx[0]]) {
            sz = R(104, c->t_u[2], 0, R(61, c->t_uav, 0, c->uav[t.idx[0]]));
            lv = konst(c, T_U, 1);
        } else {
            die(c, "resinfo sem recurso");
            return;
        }
        uint32_t e[4];
        for (int k = 0; k < n; k++) {
            const int s = t.swz[cm[k]];
            e[k] = s < 2 ? R(81, c->t_u[1], 0, sz, (uint32_t)s) : s == 3 ? lv : konst(c, T_U, 0);
            if (kind != 2) e[k] = R(112, c->t_f[1], 0, e[k]);
            if (kind == 1 && s < 2) e[k] = R(136, c->t_f[1], 0, konst(c, T_F, 0x3F800000u), e[k]);
        }
        const int ty = kind == 2 ? T_U : T_F;
        dst(c, &d, n == 1 ? e[0] : res(c, 80, ty == T_U ? c->t_u[n] : c->t_f[n], 0, (uint32_t)n, e), ty, 0);
        return;
    }
    if (op >= 15 && op <= 17) {   /* dp2, dp3, dp4: um escalar repetido na máscara */
        const opnd a = operand(c, &p, end), b = operand(c, &p, end);
        const int k = (int)op - 13;
        const uint32_t x = src(c, &a, id4, k, T_F), y = src(c, &b, id4, k, T_F), v = R(148, c->t_f[1], mp, x, y);
        const uint32_t r4[4] = {v, v, v, v};
        dst(c, &d, n == 1 ? v : res(c, 80, c->t_f[n], mp, (uint32_t)n, r4), T_F, sat);
        return;
    }
    if (op == 78 || op == 38) {   /* dois destinos: udiv (quociente, resto), imul (alto, baixo) */
        const opnd d2 = operand(c, &p, end), a = operand(c, &p, end), b = operand(c, &p, end);
        if (op == 38 && d.type != 13) die(c, "imul com a parte alta");
        const opnd *ds[2] = {&d, &d2};
        uint32_t v[2] = {0, 0};
        for (int k = 0; k < 2; k++) {
            if (ds[k]->type == 13) continue;
            int m[4];
            const int nn = comps_of(ds[k]->mask, m);
            const uint32_t x = src(c, &a, m, nn, T_U), y = src(c, &b, m, nn, T_U);
            v[k] = R(op == 38 ? 132 : k ? 137 : 134, c->t_u[nn], 0, x, y);
        }
        for (int k = 0; k < 2; k++) if (v[k]) dst(c, ds[k], v[k], T_U, 0);
        return;
    }

    /* componente a componente: até 3 fontes */
    static const struct { uint8_t op, nsrc, in, out; uint16_t spv; uint8_t ext; } tab[] = {
        {0, 2, T_F, T_F, 129, 0},   /* add */    {56, 2, T_F, T_F, 133, 0},  /* mul */   {14, 2, T_F, T_F, 136, 0},  /* div */
        {51, 2, T_F, T_F, 0, 79},   /* min */    {52, 2, T_F, T_F, 0, 80},   /* max */   {25, 1, T_F, T_F, 0, 29},   /* exp */
        {47, 1, T_F, T_F, 0, 30},   /* log */    {75, 1, T_F, T_F, 0, 31},   /* sqrt */  {26, 1, T_F, T_F, 0, 10},   /* frc */
        {65, 1, T_F, T_F, 0, 8},    /* round_ni */ {30, 2, T_U, T_U, 128, 0}, /* iadd */ {1, 2, T_U, T_U, 199, 0},   /* and */
        {60, 2, T_U, T_U, 197, 0},  /* or */     {43, 1, T_U, T_F, 111, 0},  /* itof */  {86, 1, T_U, T_F, 112, 0},  /* utof */
        {28, 1, T_F, T_U, 109, 0},  /* ftou */   {27, 1, T_F, T_U, 110, 0},  /* ftoi */
    };
    const uint32_t *tf = c->t_f, *tu = c->t_u;
    opnd s[3];
#define SRC(k, ty) (s[k] = operand(c, &p, end), src(c, &s[k], cm, n, ty))
    for (size_t i = 0; i < sizeof tab / sizeof *tab; i++) {
        if (tab[i].op != op) continue;
        const uint32_t ot = tab[i].out == T_F ? tf[n] : tu[n];
        const uint32_t a = SRC(0, tab[i].in), b = tab[i].nsrc > 1 ? SRC(1, tab[i].in) : 0;
        const int m = mp && tab[i].out == T_F;
        uint32_t v;
        if (tab[i].ext) v = b ? R(12, ot, m, c->glsl, tab[i].ext, a, b) : R(12, ot, m, c->glsl, tab[i].ext, a);
        else v = b ? R(tab[i].spv, ot, m, a, b) : R(tab[i].spv, ot, m, a);
        dst(c, &d, v, tab[i].out, sat);
        return;
    }
    switch (op) {
    case 54: {
        const uint32_t a = SRC(0, T_F);
        dst(c, &d, a, T_F, sat);
        return;
    }
    case 55: {   /* movc */
        const uint32_t a = SRC(0, T_U), x = SRC(1, T_F), y = SRC(2, T_F);
        const uint32_t b = R(171, c->t_b[n], 0, a, splat(c, T_U, 0, n));
        dst(c, &d, R(169, tf[n], mp, b, x, y), T_F, sat);
        return;
    }
    case 50: {   /* mad */
        const uint32_t a = SRC(0, T_F), b = SRC(1, T_F), e = SRC(2, T_F);
        dst(c, &d, R(129, tf[n], mp, R(133, tf[n], mp, a, b), e), T_F, sat);
        return;
    }
    case 35: {   /* imad */
        const uint32_t a = SRC(0, T_U), b = SRC(1, T_U), e = SRC(2, T_U);
        dst(c, &d, R(128, tu[n], 0, R(132, tu[n], 0, a, b), e), T_U, 0);
        return;
    }
    case 41: case 42: case 85: {   /* ishl, ishr, ushr: só os 5 bits baixos contam */
        const uint32_t a = SRC(0, T_U), b = R(199, tu[n], 0, SRC(1, T_U), splat(c, T_U, 31, n));
        dst(c, &d, R(op == 41 ? 196 : op == 42 ? 195 : 194, tu[n], 0, a, b), T_U, 0);
        return;
    }
    case 24: case 29: case 49: case 57: {   /* eq, ge, lt, ne (float) */
        const uint32_t a = SRC(0, T_F), b = SRC(1, T_F);
        dst(c, &d, mask_of(c, R(op == 24 ? 180 : op == 29 ? 190 : op == 49 ? 184 : 183, c->t_b[n], 0, a, b), n), T_U, 0);
        return;
    }
    case 32: case 39: case 33: case 34: case 79: case 80: {   /* ieq, ine, ige, ilt, ult, uge */
        const uint32_t a = SRC(0, T_U), b = SRC(1, T_U);
        const uint32_t cmp = op == 32 ? 170 : op == 39 ? 171 : op == 33 ? 175 : op == 34 ? 177 : op == 79 ? 176 : 174;
        dst(c, &d, mask_of(c, R(cmp, c->t_b[n], 0, a, b), n), T_U, 0);
        return;
    }
    default: die(c, "instrução %u sem tradução", (unsigned)op);
    }
#undef SRC
}

/* ---- arquivo ---- */

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Copia o SHEX (alinhado) para c->t. */
static void open_shex(cx *c, const uint8_t *b, size_t n)
{
    if (n < 32 || le32(b) != 0x43425844u) die(c, "sem a assinatura DXBC");
    const uint32_t nc = le32(b + 28);
    if (nc > 64 || 32u + 4u * (size_t)nc > n) die(c, "cabeçalho inválido");
    for (uint32_t i = 0; i < nc; i++) {
        const uint32_t o = le32(b + 32 + 4u * (size_t)i);
        if (o > n || n - o < 16) die(c, "bloco %u fora do arquivo", (unsigned)i);
        const uint32_t tag = le32(b + o);
        if (tag != 0x58454853u && tag != 0x52444853u) continue;   /* SHEX, SHDR */
        const uint32_t ver = le32(b + o + 8), nt = le32(b + o + 12);
        if (ver >> 16 != 5) die(c, "não é compute shader (tipo %u)", (unsigned)(ver >> 16));
        if (nt < 2 || nt > (n - o - 8) / 4) die(c, "código cortado");
        uint32_t *t = malloc(nt * sizeof *t);
        if (!t) die(c, "sem memória");
        for (uint32_t k = 0; k < nt; k++) t[k] = le32(b + o + 8 + 4u * (size_t)k);
        c->t = t;
        c->nt = nt;
        return;
    }
    die(c, "sem código (SHEX)");
}

static void walk(cx *c, int decls, int make)
{
    int body = 0;
    for (uint32_t i = 2; i < c->nt;) {
        const uint32_t w = c->t[i], op = w & 0x7FF;
        uint32_t len = w >> 24 & 0x7F;
        c->at = i;
        if (op == 53) len = i + 1 < c->nt ? c->t[i + 1] : 0;   /* customdata: comentário (uso de tabela imediata falha no operando) */
        if (!len || len > c->nt - i) die(c, "instrução %u cortada", (unsigned)op);
        if (op != 53 && op != 58) {
            const int de = is_decl(op);
            if (de && body) die(c, "declaração depois do código");
            if (!de) body = 1;
            if (de && decls) declare(c, w, i + 1, i + len, make);
            else if (!de && !decls) instr(c, w, i + 1, i + len);
        }
        i += len;
    }
}

static uint32_t len_at(cx *c, uint32_t i) { return (c->t[i] & 0x7FF) == 53 ? c->t[i + 1] : c->t[i] >> 24 & 0x7F; }

/* O corpo com split > 1: cada trecho entre barreiras (ou até o ret) sai uma vez por thread, e a barreira uma vez só. Vale porque
 * dentro de um trecho as threads não podem depender umas das outras. walk(c, 1, 1) já conferiu os tamanhos. */
static void split_body(cx *c)
{
    const uint32_t v3 = c->t_u[3], step = c->r.tg[1] / c->split;
    uint32_t b[3];
    for (int i = 0; i < 3; i++) b[i] = c->in[i] ? R(61, v3, 0, c->in[i]) : 0;
    const uint32_t tg = R(80, v3, 0, konst(c, T_U, c->r.tg[0]), konst(c, T_U, c->r.tg[1]), konst(c, T_U, c->r.tg[2]));
    for (uint32_t k = 0; k < c->split; k++) {
        const uint32_t off = R(80, v3, 0, konst(c, T_U, 0), konst(c, T_U, k * step), konst(c, T_U, 0));
        c->sin[k][1] = b[1];
        c->sin[k][2] = R(128, v3, 0, b[2], off);
        c->sin[k][0] = R(128, v3, 0, R(132, v3, 0, b[1], tg), c->sin[k][2]);   /* o GlobalInvocationId do driver usa o grupo menor */
    }
    for (uint32_t from = 2, i = 2; i < c->nt; i += len_at(c, i)) {
        const uint32_t op = c->t[i] & 0x7FF;
        if (op != 190 && op != 62) continue;
        for (c->copy = 0; c->copy < c->split; c->copy++)
            for (uint32_t j = from; j < i; j += len_at(c, j)) {
                const uint32_t w = c->t[j], o = w & 0x7FF;
                c->at = j;
                if (o != 53 && o != 58 && !is_decl(o)) instr(c, w, j + 1, j + len_at(c, j));
            }
        c->copy = 0;
        c->at = i;
        instr(c, c->t[i], i + 1, i + len_at(c, i));
        from = i + len_at(c, i);
        if (op == 62 && from < c->nt) die(c, "código depois do ret");
    }
}

static void free_cx(cx *c)
{
    free((void *)(uintptr_t)c->t);
    free(c->deco.w); free(c->glob.w); free(c->vars.w); free(c->body.w);
    free(c);
}

int vk2_fg_dxbc_reflect(const uint8_t *code, size_t n, vk2_fg_refl *r, char *err, size_t errsz)
{
    cx *c = calloc(1, sizeof *c);
    if (!c) { snprintf(err, errsz, "sem memória"); return -1; }
    c->err = err;
    c->errsz = errsz;
    if (setjmp(c->fail)) { free_cx(c); return -1; }
    open_shex(c, code, n);
    c->split = 1;
    walk(c, 1, 0);
    *r = c->r;
    free_cx(c);
    return 0;
}

int vk2_fg_dxbc_to_spirv(const uint8_t *code, size_t n, uint32_t uav_fmt, int relaxed, uint32_t max_inv, uint32_t **out, size_t *nwords,
                         vk2_fg_refl *r, char *err, size_t errsz)
{
    cx *c = calloc(1, sizeof *c);
    if (!c) { snprintf(err, errsz, "sem memória"); return -1; }
    c->err = err;
    c->errsz = errsz;
    if (setjmp(c->fail)) { free_cx(c); return -1; }
    open_shex(c, code, n);
    c->id = 1;
    c->relaxed = relaxed;
    c->uav_fmt = uav_fmt;
    c->split = 1;
    const uint32_t main_id = nid(c), t_fn = nid(c), entry = nid(c), exit_l = nid(c);
    c->glsl = nid(c);
    c->t_void = nid(c); EMIT(glob, 19, c->t_void);
    EMIT(glob, 33, t_fn, c->t_void);
    c->t_bool = c->t_b[1] = nid(c); EMIT(glob, 20, c->t_bool);
    c->t_f[1] = nid(c); EMIT(glob, 22, c->t_f[1], 32u);
    c->t_u[1] = nid(c); EMIT(glob, 21, c->t_u[1], 32u, 0u);
    for (uint32_t i = 2; i <= 4; i++) {
        c->t_f[i] = nid(c); EMIT(glob, 23, c->t_f[i], c->t_f[1], i);
        c->t_u[i] = nid(c); EMIT(glob, 23, c->t_u[i], c->t_u[1], i);
        c->t_b[i] = nid(c); EMIT(glob, 23, c->t_b[i], c->t_bool, i);
    }
    c->t_img = nid(c); EMIT(glob, 25, c->t_img, c->t_f[1], 1u, 0u, 0u, 0u, 1u, 0u);
    c->t_uav = nid(c); EMIT(glob, 25, c->t_uav, c->t_f[1], 1u, 0u, 0u, 0u, 2u, uav_fmt);
    c->t_samp = nid(c); EMIT(glob, 26, c->t_samp);
    c->t_simg = nid(c); EMIT(glob, 27, c->t_simg, c->t_img);
    c->p_ff4 = nid(c); EMIT(glob, 32, c->p_ff4, 7u, c->t_f[4]);
    c->p_uf4 = nid(c); EMIT(glob, 32, c->p_uf4, 2u, c->t_f[4]);
    c->p_wu = nid(c); EMIT(glob, 32, c->p_wu, 4u, c->t_u[1]);
    c->ifs[0].merge = exit_l;
    walk(c, 1, 0);   /* só para saber o tamanho do grupo */
    const vk2_fg_refl sz = c->r;
    memset(&c->r, 0, sizeof c->r);
    c->tgsm_stride = 0;
    if (!sz.tg[0] || !sz.tg[1] || !sz.tg[2]) die(c, "sem dcl_thread_group");
    c->split = 1;
    while ((uint32_t)sz.tg[0] * sz.tg[1] * sz.tg[2] / c->split > max_inv)
        if ((c->split *= 2) > MAX_SPLIT || sz.tg[1] % c->split) die(c, "grupo de %ux%ux%u não cabe no limite de %u invocações", sz.tg[0], sz.tg[1], sz.tg[2], (unsigned)max_inv);
    walk(c, 1, 1);
    if (c->split > 1) {   /* as três entradas existem, mesmo que o shader só declare uma */
        static const uint32_t bi[3] = {28, 26, 27};
        for (int i = 1; i < 3; i++) if (!c->in[i]) {
            c->in[i] = global(c, 1, c->t_u[3]);
            EMIT(deco, 71, c->in[i], 11u, bi[i]);
        }
        c->in[0] = c->in[0] ? c->in[0] : c->in[1];   /* marca de "declarada": sin[] já vem calculada */
        split_body(c);
        if (c->in[0] == c->in[1]) c->in[0] = 0;
    } else {
        walk(c, 0, 1);
    }
    if (!c->done || c->nif) die(c, "o código não termina em ret");

    buf o = {0};
    const buf save = c->vars;   /* vars vai entre o rótulo de entrada e o corpo */
    c->vars = o;
#define P(...) EMIT(vars, __VA_ARGS__)
    put(c, &c->vars, 0x07230203u);
    put(c, &c->vars, 0x00010300u);
    put(c, &c->vars, 0);
    put(c, &c->vars, c->id);
    put(c, &c->vars, 0);
    P(17, 1u);    /* Shader */
    P(17, 50u);   /* ImageQuery */
    if (uav_fmt == VK2_FG_SPV_R8) P(17, 49u);   /* StorageImageExtendedFormats */
    P(11, c->glsl, 0x4C534C47u, 0x6474732Eu, 0x3035342Eu, 0u);   /* "GLSL.std.450" */
    P(14, 0u, 1u);
    uint32_t ep[8] = {5, main_id, 0x6E69616Du, 0}, nep = 4;   /* GLCompute "main" */
    for (int i = 0; i < 3; i++) if (c->in[i]) ep[nep++] = c->in[i];
    ops(c, &c->vars, 15, nep, ep);
    P(16, main_id, 17u, (uint32_t)c->r.tg[0], (uint32_t)c->r.tg[1] / c->split, (uint32_t)c->r.tg[2]);
#undef P
    for (size_t i = 0; i < c->deco.n; i++) put(c, &c->vars, c->deco.w[i]);
    for (size_t i = 0; i < c->glob.n; i++) put(c, &c->vars, c->glob.w[i]);
    EMIT(vars, 54, c->t_void, main_id, 0u, t_fn);
    EMIT(vars, 248, entry);
    for (size_t i = 0; i < save.n; i++) put(c, &c->vars, save.w[i]);
    for (size_t i = 0; i < c->body.n; i++) put(c, &c->vars, c->body.w[i]);
    EMIT(vars, 248, exit_l);
    put(c, &c->vars, 1u << 16 | 253u);
    put(c, &c->vars, 1u << 16 | 56u);
    free(save.w);
    *out = c->vars.w;
    *nwords = c->vars.n;
    *r = c->r;
    c->vars.w = NULL;
    free_cx(c);
    return 0;
}
