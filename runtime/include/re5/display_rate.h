/*
 * display_rate.h - taxa da tela no Android: quem escolhe é o jogo (DISPLAY.RefreshRate do config.ini).
 * RE5_DISPLAY_RATES="60,90,120" (GameActivity) diz as taxas do aparelho; o vk2 as anuncia ao jogo em
 * EnumAdapterModes, então o menu dele as oferece. Sem estado aqui; testado em test_display_rate.c.
 */
#ifndef RE5_DISPLAY_RATE_H
#define RE5_DISPLAY_RATE_H

#include <stdlib.h>
#include <string.h>

#define RE5_MAX_RATES 8

/* "60,90,120" -> {60,90,120}, sem repetidas nem absurdas. Vazio ou inválido: {60}. */
static inline int re5_parse_rates(const char *s, int out[RE5_MAX_RATES])
{
    int n = 0;
    while (s && *s && n < RE5_MAX_RATES) {
        char *end;
        long v = strtol(s, &end, 10);
        if (end == s) break;
        int dup = 0;
        for (int i = 0; i < n; i++) dup |= out[i] == (int)v;
        if (v >= 24 && v <= 500 && !dup) out[n++] = (int)v;
        s = *end == ',' ? end + 1 : end;
        if (*end && *end != ',') break;
    }
    if (!n) out[n++] = 60;
    return n;
}

/* "120Hz" -> 120; outro texto -> 0. */
static inline int re5_parse_hz(const char *v)
{
    long hz = v ? strtol(v, NULL, 10) : 0;
    return hz >= 24 && hz <= 500 ? (int)hz : 0;
}

#endif
