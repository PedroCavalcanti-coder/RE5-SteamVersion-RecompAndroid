/*
 * test_shadow_pages.c - rastreio por páginas do Unlock parcial (re5/shadow_pages.h) e o custo de cada método.
 * Só cabeçalhos: compila sozinho com o NDK e roda no celular por adb (scripts/teste_unlock_a54.sh). Fora do Linux não há
 * pagemap: sai com 77 (pulado).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "re5/shadow_mark.h"
#include "re5/shadow_pages.h"

#if !defined(__linux__)
int main(void) { return 77; }
#else
#include <time.h>

static uint32_t seed = 777;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int bad;
#define CHECK(c) do { if (!(c)) { bad++; printf("falhou linha %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    enum { SZ = 2500000, PAD = 5000 };
    if (re5_pages_fd() < 0) { puts("pagemap indisponivel neste aparelho"); return 77; }
    uint8_t *raw = malloc(SZ + 2 * PAD), *sh = raw + 1234;   /* desalinhada, com vizinhos do heap nas pontas */
    uint8_t *host = malloc(SZ), *want = malloc(SZ), *wrote = malloc(SZ);
    memset(raw, 0x3C, SZ + 2 * PAD);
    CHECK(re5_pages_begin(sh, SZ));
    for (int r = 0; r < 60; r++) {
        uint32_t off = r & 1 ? rnd(9000) : 0, size = r & 1 ? 1 + rnd(SZ - off) : SZ;
        memset(host, 0xEE, SZ); memset(want, 0xEE, SZ); memset(wrote, 0, SZ);
        for (uint32_t k = rnd(9); k > 0; k--) {
            uint32_t a = off + rnd(size), n = 1 + rnd(rnd(4) ? 300 : 90000);
            if (n > off + size - a) n = off + size - a;
            for (uint32_t i = 0; i < n; i++) sh[a + i] = want[a + i] = (uint8_t)(rnd(3) ? rnd(256) : 0);
            memset(wrote + a, 1, n);
        }
        CHECK(re5_pages_flush(sh, SZ, host + off, off, size) <= size);
        int lost = 0, out = 0;
        for (uint32_t i = 0; i < SZ; i++) {
            lost += wrote[i] && host[i] != want[i];
            out += (i < off || i >= off + size) && host[i] != 0xEE;
        }
        CHECK(!lost); CHECK(!out);
    }
    for (int i = 0; i < 1234; i++) CHECK(raw[i] == 0x3C);                 /* os vizinhos do heap não são devolvidos */
    for (int i = 0; i < 2000; i++) CHECK(sh[SZ + i] == 0x3C);
    /* sem DISCARD: a sombra volta ao conteúdo do host, e o que está sendo escrito fica */
    re5_pages_flush(sh, SZ, host, 0, SZ);
    memset(host, 0x5A, SZ);
    memset(sh + 100000, 0x11, 4096 * 3);
    re5_pages_restore(sh, host, SZ);
    CHECK(sh[500000] == 0x5A); CHECK(sh[104096] == 0x11);

    /* custo: 5 MB travados, 0,8% escrito em 7 fatias (o que o jogo faz) */
    enum { B = 5 << 20 };
    uint8_t *g = malloc(B), *h = malloc(B);
    memset(g, 1, B); memset(h, 1, B);
    for (int m = 0; m < 3; m++) {
        if (m == 1) re5_mark_fill(g, 0, B);
        if (m == 2) re5_pages_begin(g, B);
        double t = 0;
        for (int r = 0; r < 200; r++) {
            for (int w = 0; w < 7; w++) memset(g + w * (B / 7), r, 6000);
            double a = now();
            if (m == 0) memcpy(h, g, B);
            else if (m == 1) re5_mark_flush(g, h, 0, B);
            else re5_pages_flush(g, B, h, 0, B);
            t += now() - a;
        }
        printf("%s %.3f ms por Unlock de 5 MB\n", m == 0 ? "inteira" : m == 1 ? "marca  " : "paginas", t / 200);
    }
    printf(bad ? "%d falha(s)\n" : "ok\n", bad);
    return bad != 0;
}
#endif
