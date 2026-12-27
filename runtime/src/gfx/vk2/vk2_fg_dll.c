/* vk2_fg_dll.c - leitor mínimo de recursos de um PE32/PE32+ (ver vk2_fg_dll.h). Todo acesso confere os limites. */
#include "vk2_fg_dll.h"

#include <stdio.h>
#include <string.h>

static int in(const vk2_fg_dll *d, size_t off, size_t len) { return off <= d->n && len <= d->n - off; }

static uint32_t rd(const vk2_fg_dll *d, size_t off, int bytes, int *ok)
{
    uint32_t v = 0;
    if (!in(d, off, (size_t)bytes)) { *ok = 0; return 0; }
    for (int i = 0; i < bytes; i++) v |= (uint32_t)d->b[off + (size_t)i] << (8 * i);
    return v;
}

/* RVA -> deslocamento no arquivo; len bytes têm de caber na seção. (size_t)-1 = não. */
static size_t rva(const vk2_fg_dll *d, uint32_t r, uint32_t len)
{
    int ok = 1;
    for (uint32_t i = 0; i < d->nsec; i++) {
        const size_t s = d->sec + 40u * (size_t)i;
        const uint32_t va = rd(d, s + 12, 4, &ok), raw = rd(d, s + 16, 4, &ok), ptr = rd(d, s + 20, 4, &ok);
        if (!ok) break;
        if (r >= va && r - va <= raw && len <= raw - (r - va) && in(d, (size_t)ptr + (r - va), len)) return (size_t)ptr + (r - va);
    }
    return (size_t)-1;
}

int vk2_fg_dll_open(vk2_fg_dll *d, const uint8_t *b, size_t n, char *err, size_t errsz)
{
    int ok = 1;
    memset(d, 0, sizeof *d);
    d->b = b;
    d->n = n;
    if (rd(d, 0, 2, &ok) != 0x5A4Du || !ok) { snprintf(err, errsz, "não é um arquivo do Windows (sem 'MZ')"); return -1; }
    const size_t pe = rd(d, 0x3C, 4, &ok);
    if (rd(d, pe, 4, &ok) != 0x4550u || !ok) { snprintf(err, errsz, "não é uma DLL do Windows (sem 'PE')"); return -1; }
    d->nsec = rd(d, pe + 6, 2, &ok);
    const uint32_t osz = rd(d, pe + 20, 2, &ok), magic = rd(d, pe + 24, 2, &ok);
    const size_t dirs = pe + 24 + (magic == 0x20Bu ? 112 : 96);
    d->sec = pe + 24 + osz;
    const uint32_t r = rd(d, dirs + 16, 4, &ok);
    if (!ok || (magic != 0x20Bu && magic != 0x10Bu)) { snprintf(err, errsz, "cabeçalho da DLL cortado ou desconhecido"); return -1; }
    d->rsrc = r ? rva(d, r, 16) : (size_t)-1;
    if (d->rsrc == (size_t)-1) { snprintf(err, errsz, "a DLL não tem recursos (não é a Lossless.dll?)"); return -1; }
    return 0;
}

/* Entrada de número id no diretório em dir (deslocamento no arquivo); any: a primeira. 0 = não há. */
static uint32_t entry(const vk2_fg_dll *d, size_t dir, uint32_t id, int any)
{
    int ok = 1;
    const uint32_t cnt = rd(d, dir + 12, 2, &ok) + rd(d, dir + 14, 2, &ok);
    for (uint32_t i = 0; ok && i < cnt; i++) {
        const uint32_t k = rd(d, dir + 16 + 8u * (size_t)i, 4, &ok), v = rd(d, dir + 20 + 8u * (size_t)i, 4, &ok);
        if (ok && (any || k == id)) return v;
    }
    return 0;
}

const uint8_t *vk2_fg_dll_rcdata(const vk2_fg_dll *d, uint32_t id, size_t *size)
{
    int ok = 1;
    const uint32_t t = entry(d, d->rsrc, 10, 0);
    if (!(t >> 31)) return NULL;
    const uint32_t r = entry(d, d->rsrc + (t & 0x7FFFFFFFu), id, 0);
    if (!(r >> 31)) return NULL;
    const uint32_t l = entry(d, d->rsrc + (r & 0x7FFFFFFFu), 0, 1);
    if (!l || l >> 31) return NULL;
    const uint32_t va = rd(d, d->rsrc + l, 4, &ok), sz = rd(d, d->rsrc + l + 4, 4, &ok);
    const size_t off = ok && sz ? rva(d, va, sz) : (size_t)-1;
    if (off == (size_t)-1) return NULL;
    *size = sz;
    return d->b + off;
}
