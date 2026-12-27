/*
 * shadow_mark.h - no Unlock de vertex/index buffer, copia para o host só o que o jogo escreveu.
 *
 * O RE5 trava o buffer dinâmico INTEIRO (5-8 MB) com DISCARD duas vezes por quadro e escreve só o começo da fatia de
 * cada worker. Copiar tudo para a memória da GPU (sem cache) custava 387 ms por segundo da thread principal no A54,
 * na cena pesada (simpleperf, 2026-12-22). No Windows o write watch diz quais páginas mudaram; no Android as
 * alternativas do sistema perdem: madvise + pagemap custa mais que copiar quando o jogo escreve mais de ~15% (falta de
 * página, medido no A54 em 2026-12-23).
 *
 * Aqui a sombra fica preenchida com uma marca. Bloco igual à marca = não escrito. O bloco escrito é copiado e volta a
 * ter a marca. Exato, salvo um bloco em que o jogo escrevesse só a marca, do começo ao fim. O que não foi escrito
 * depois de um DISCARD é indefinido no D3D9, então não precisa chegar ao host.
 * A marca é um float quase zero: bytes que o jogo pule dentro de um bloco escrito não viram um vértice absurdo.
 */
#ifndef RE5_SHADOW_MARK_H
#define RE5_SHADOW_MARK_H

#include <stdint.h>
#include <string.h>

#include "re5/stream_copy.h"

#define RE5_MARK_WORD  0x00800001u
#define RE5_MARK_BLOCK 1024u
#define RE5_MARK_RUN   32768u    /* copia e remarca de 32 em 32 KB: o trecho ainda está no cache */
#define RE5_MARK_MIN   256u      /* ponta de bloco menor que isto: copia sem perguntar */

static inline const uint8_t *re5_mark_block(void)
{
    static uint32_t k[RE5_MARK_BLOCK / 4];
    if (__atomic_load_n(&k[RE5_MARK_BLOCK / 4 - 1], __ATOMIC_ACQUIRE) != RE5_MARK_WORD)
        for (uint32_t i = 0; i < RE5_MARK_BLOCK / 4; i++) __atomic_store_n(&k[i], RE5_MARK_WORD, __ATOMIC_RELEASE);
    return (const uint8_t *)k;
}

/* Fim do bloco que contém `off`, sem passar de `end`. */
static inline uint32_t re5_mark_next(uint32_t off, uint32_t end)
{
    uint32_t room = RE5_MARK_BLOCK - (off & (RE5_MARK_BLOCK - 1));
    return room < end - off ? off + room : end;
}

static inline void re5_mark_fill(uint8_t *shadow, uint32_t off, uint32_t end)
{
    const uint8_t *k = re5_mark_block();
    for (uint32_t n; off < end; off = n) {
        n = re5_mark_next(off, end);
        memcpy(shadow + off, k + (off & (RE5_MARK_BLOCK - 1)), n - off);
    }
}

/* O pedaço [off, n) de um bloco ainda é a marca? */
static inline int re5_mark_clean(const uint8_t *shadow, uint32_t off, uint32_t n)
{
    return memcmp(shadow + off, re5_mark_block() + (off & (RE5_MARK_BLOCK - 1)), n - off) == 0;
}

/* Copia para `host` (o endereço de `off`) o que foi escrito em [off, off + size) da sombra e remarca. Devolve os bytes. */
static inline uint64_t re5_mark_flush(uint8_t *shadow, uint8_t *host, uint32_t off, uint32_t size)
{
    const uint32_t start = off, end = off + size;
    uint64_t copied = 0;
    while (off < end) {
        uint32_t n = re5_mark_next(off, end);
        if (n - off >= RE5_MARK_MIN && re5_mark_clean(shadow, off, n)) {
            off = n;
            continue;
        }
        uint32_t e = n;
        while (e < end && e - off < RE5_MARK_RUN) {
            n = re5_mark_next(e, end);
            if (n - e >= RE5_MARK_MIN && re5_mark_clean(shadow, e, n)) break;
            e = n;
        }
        re5_copy_big(host + (off - start), shadow + off, e - off);
        re5_mark_fill(shadow, off, e);
        copied += e - off;
        off = e;
    }
    return copied;
}

/* Volta a sombra ao conteúdo do host (o jogo travou sem DISCARD e pode ler). O que o jogo escreveu numa trava ainda
 * aberta fica. */
static inline void re5_mark_restore(uint8_t *shadow, const uint8_t *host, uint32_t total)
{
    for (uint32_t off = 0, n; off < total; off = n) {
        n = re5_mark_next(off, total);
        if (re5_mark_clean(shadow, off, n)) memcpy(shadow + off, host + off, n - off);
    }
}

#endif /* RE5_SHADOW_MARK_H */
