/*
 * shadow_pages.h - quais páginas da sombra de um buffer o jogo escreveu, pelo /proc/self/pagemap (Linux/Android).
 *
 * Método principal do Unlock parcial no Android; shadow_mark.h (varrer a sombra) é a reserva. No A54 o jogo travou
 * 73 GB e escreveu 0,8% (2026-12-23): varrer lia 1,7 GB/s da memória e comia o ganho. Aqui a página copiada é devolvida ao
 * sistema (MADV_DONTNEED); no Unlock seguinte, página presente (ou no swap) = o jogo tocou nela. Custa uma leitura de 8 bytes
 * por página de 4 KB e uma falta de página por página escrita. Só perde para a cópia inteira quando o jogo escreve mais
 * de ~15% do buffer (medido no A54): RE5_PAGES_HEAVY.
 *
 * As páginas das pontas, divididas com outros blocos do heap do jogo, nunca são devolvidas: vão inteiras em toda cópia.
 */
#ifndef RE5_SHADOW_PAGES_H
#define RE5_SHADOW_PAGES_H

#include <stdint.h>
#include <string.h>

#define RE5_PAGES_HEAVY 4u    /* escreveu mais de 1/4 do travado: este buffer fica na cópia inteira */

#if defined(__linux__)
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "re5/stream_copy.h"

static inline int re5_pages_read(int fd, uintptr_t va, uint64_t *e, size_t n, size_t pg)
{
    return pread64(fd, e, n * 8, (off64_t)(va / pg * 8)) == (ssize_t)(n * 8);
}

/* pagemap aberto e conferido (página tocada aparece, intocada e devolvida não), ou -1. */
static inline int re5_pages_fd(void)
{
    static int fd = -2;
    int cur = __atomic_load_n(&fd, __ATOMIC_ACQUIRE);
    if (cur != -2) return cur;
    size_t pg = (size_t)sysconf(_SC_PAGESIZE);
    int f = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC), ok = 0;
    uint8_t *p = mmap(NULL, 3 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p != MAP_FAILED) {
        uint64_t e[3];
        madvise(p, 3 * pg, MADV_NOHUGEPAGE);
        *(volatile uint8_t *)(p + pg) = 1;
        ok = f >= 0 && re5_pages_read(f, (uintptr_t)p, e, 3, pg) && !(e[0] >> 62) && (e[1] >> 62) && !(e[2] >> 62);
        ok = ok && madvise(p + pg, pg, MADV_DONTNEED) == 0 && re5_pages_read(f, (uintptr_t)p, e, 3, pg) && !(e[1] >> 62);
        munmap(p, 3 * pg);
    }
    if (!ok && f >= 0) { close(f); f = -1; }
    int want = -2;
    if (!__atomic_compare_exchange_n(&fd, &want, f, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        if (f >= 0) close(f);
        return want;
    }
    return f;
}

/* Páginas só da sombra: [*lo, *hi). Vazio = 0. */
static inline int re5_pages_inner(const uint8_t *shadow, uint32_t total, uintptr_t *lo, uintptr_t *hi, size_t pg)
{
    *lo = ((uintptr_t)shadow + pg - 1) & ~(uintptr_t)(pg - 1);
    *hi = ((uintptr_t)shadow + total) & ~(uintptr_t)(pg - 1);
    return *hi > *lo;
}

/* Passa a rastrear: devolve as páginas da sombra. 0 = não dá. */
static inline int re5_pages_begin(uint8_t *shadow, uint32_t total)
{
    uintptr_t lo, hi;
    size_t pg = (size_t)sysconf(_SC_PAGESIZE);
    if (re5_pages_fd() < 0 || !re5_pages_inner(shadow, total, &lo, &hi, pg)) return 0;
    madvise((void *)lo, hi - lo, MADV_NOHUGEPAGE);
    return madvise((void *)lo, hi - lo, MADV_DONTNEED) == 0;
}

/* Copia para `host` (o endereço de `off`) as páginas tocadas em [off, off + size) e as devolve. Devolve os bytes copiados. */
static inline uint64_t re5_pages_flush(uint8_t *shadow, uint32_t total, uint8_t *host, uint32_t off, uint32_t size)
{
    const size_t pg = (size_t)sysconf(_SC_PAGESIZE);
    const uintptr_t a = (uintptr_t)shadow + off, b = a + size;
    uintptr_t ilo = 0, ihi = 0;
    uint64_t e[256], copied = 0;
    const int fd = re5_pages_fd();
    if (!size) return 0;
    if (!re5_pages_inner(shadow, total, &ilo, &ihi, pg)) ilo = ihi = 0;
    for (uintptr_t p = a & ~(uintptr_t)(pg - 1); p < b;) {
        size_t n = (b - p + pg - 1) / pg;
        if (n > 256) n = 256;
        if (!re5_pages_read(fd, p, e, n, pg)) memset(e, 0xFF, n * 8);   /* não deu para saber: copia */
        for (size_t i = 0; i < n;) {
            if (!(e[i] >> 62)) { i++; continue; }
            size_t j = i + 1;
            while (j < n && (e[j] >> 62)) j++;
            uintptr_t s = p + i * pg, t = p + j * pg;
            uintptr_t cs = s > a ? s : a, ct = t < b ? t : b;
            re5_copy_big(host + (cs - a), (const void *)cs, ct - cs);
            copied += ct - cs;
            /* devolve só o que é da sombra e foi copiado por inteiro */
            uintptr_t ds = (cs + pg - 1) & ~(uintptr_t)(pg - 1), dt = ct & ~(uintptr_t)(pg - 1);
            if (ds < ilo) ds = ilo;
            if (dt > ihi) dt = ihi;
            if (dt > ds) madvise((void *)ds, dt - ds, MADV_DONTNEED);
            i = j;
        }
        p += n * pg;
    }
    return copied;
}

/* Volta a sombra ao conteúdo do host; o que o jogo tocou (trava ainda aberta) fica. */
static inline void re5_pages_restore(uint8_t *shadow, const uint8_t *host, uint32_t total)
{
    const size_t pg = (size_t)sysconf(_SC_PAGESIZE);
    uintptr_t lo, hi;
    if (!re5_pages_inner(shadow, total, &lo, &hi, pg)) return;
    for (uintptr_t p = lo; p < hi; p += pg) {
        uint64_t e;
        if (re5_pages_read(re5_pages_fd(), p, &e, 1, pg) && !(e >> 62))
            memcpy((void *)p, host + (p - (uintptr_t)shadow), pg);
    }
}
#else
static inline int re5_pages_begin(uint8_t *s, uint32_t t) { (void)s; (void)t; return 0; }
static inline uint64_t re5_pages_flush(uint8_t *s, uint32_t t, uint8_t *h, uint32_t o, uint32_t n)
{ (void)s; (void)t; (void)h; (void)o; (void)n; return 0; }
static inline void re5_pages_restore(uint8_t *s, const uint8_t *h, uint32_t t) { (void)s; (void)h; (void)t; }
#endif

#endif /* RE5_SHADOW_PAGES_H */
