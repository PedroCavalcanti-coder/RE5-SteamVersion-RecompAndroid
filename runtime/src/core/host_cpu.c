/*
 * host_cpu.c - nome e clock do processador real do aparelho (ver re5/host_cpu.h).
 *
 * Antes o porte inventava um "Intel(R) Core(TM)2 Duo CPU E6850 @ 3.00GHz" (o jogo o mostrava no
 * benchmark). Agora o registro e o CPUID do guest dizem o nome do processador do aparelho, no PC e
 * no Android. Lido uma vez e guardado.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "re5/host_cpu.h"
#include "re5/log.h"

#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif
#if defined(_WIN32)
#include <windows.h>
#endif
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

#define NAME_MAX_LEN 47u   /* 48 bytes nas folhas 0x80000002-4, com o zero do fim */

static char g_name[NAME_MAX_LEN + 1];
static uint32_t g_mhz;
static int g_done;

/* Espaços repetidos viram um, sem espaço nas pontas (a marca do CPUID vem com preenchimento). */
static void tidy(char *s)
{
    char *w = s;
    int sp = 1;
    for (char *r = s; *r; r++) {
        if (isspace((unsigned char)*r)) {
            if (!sp) *w++ = ' ';
            sp = 1;
        } else {
            *w++ = *r;
            sp = 0;
        }
    }
    if (w > s && w[-1] == ' ') w--;
    *w = 0;
}

#if defined(__x86_64__) || defined(__i386__)
static int x86_brand(char *out, size_t cap)
{
    unsigned a, b, c, d;
    if (!__get_cpuid(0x80000000u, &a, &b, &c, &d) || a < 0x80000004u) return 0;
    uint32_t r[12];
    for (unsigned i = 0; i < 3; i++) __get_cpuid(0x80000002u + i, &r[4 * i], &r[4 * i + 1], &r[4 * i + 2], &r[4 * i + 3]);
    char s[49];
    memcpy(s, r, 48);
    s[48] = 0;
    tidy(s);
    if (!*s) return 0;
    snprintf(out, cap, "%s", s);
    return 1;
}
#endif

#if !defined(_WIN32)
/* Maior cpuinfo_max_freq (kHz) entre os núcleos: o clock de pico do cluster mais rápido. */
static uint32_t linux_max_mhz(void)
{
    uint32_t best = 0;
    for (int i = 0; i < 64; i++) {
        char p[96];
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", i);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        unsigned long khz = 0;
        if (fscanf(f, "%lu", &khz) == 1 && khz / 1000u > best) best = (uint32_t)(khz / 1000u);
        fclose(f);
    }
    return best;
}

/* Valor de "chave : valor" no /proc/cpuinfo (a primeira ocorrência). */
static int cpuinfo_field(const char *key, char *out, size_t cap)
{
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f) return 0;
    char line[256];
    int ok = 0;
    size_t n = strlen(key);
    while (!ok && fgets(line, sizeof line, f)) {
        if (strncmp(line, key, n) != 0) continue;
        char *colon = strchr(line, ':');
        if (!colon) continue;
        snprintf(out, cap, "%s", colon + 1);
        tidy(out);
        ok = *out != 0;
    }
    fclose(f);
    return ok;
}
#endif

#if defined(__ANDROID__)
static int prop(const char *name, char *out)
{
    out[0] = 0;
    return __system_property_get(name, out) > 0 && out[0];
}

/* "Fabricante Modelo" do SoC (Android 12+: ro.soc.*), senão a plataforma da placa, senão o Hardware
 * do /proc/cpuinfo. Com o clock máximo no fim, como na marca da Intel: "Samsung s5e8835 @ 2.40GHz". */
static void android_name(char *out, size_t cap, uint32_t mhz)
{
    char man[PROP_VALUE_MAX], model[PROP_VALUE_MAX], s[96] = "";
    if (prop("ro.soc.model", model)) {
        if (prop("ro.soc.manufacturer", man)) snprintf(s, sizeof s, "%s %s", man, model);
        else snprintf(s, sizeof s, "%s", model);
    } else if (prop("ro.board.platform", model) || prop("ro.hardware", model)) {
        snprintf(s, sizeof s, "%s", model);
    } else if (!cpuinfo_field("Hardware", s, sizeof s)) {
        snprintf(s, sizeof s, "ARM64");
    }
    tidy(s);
    if (mhz) snprintf(out, cap, "%s @ %u.%02uGHz", s, mhz / 1000u, (mhz % 1000u) / 10u);
    else snprintf(out, cap, "%s", s);
}
#endif

static void detect(void)
{
    char s[128] = "";
    const char *forced = getenv("RE5_CPU_NAME");
#if defined(_WIN32)
    DWORD mhz = 0, sz = sizeof mhz;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "~MHz",
                     RRF_RT_REG_DWORD, NULL, &mhz, &sz) == ERROR_SUCCESS)
        g_mhz = (uint32_t)mhz;
#else
    g_mhz = linux_max_mhz();
#endif
    if (forced && *forced) {
        snprintf(s, sizeof s, "%s", forced);
    } else {
#if defined(__ANDROID__)
        android_name(s, sizeof s, g_mhz);
#elif defined(__x86_64__) || defined(__i386__)
        if (!x86_brand(s, sizeof s)) snprintf(s, sizeof s, "x86-64");
#else
        if (!cpuinfo_field("model name", s, sizeof s) && !cpuinfo_field("Hardware", s, sizeof s))
            snprintf(s, sizeof s, "CPU");
#endif
    }
    tidy(s);
    snprintf(g_name, sizeof g_name, "%s", s);   /* corta em 47: é o que cabe no CPUID */
    if (!g_mhz || g_mhz > 10000u) g_mhz = 3000u;
    RE5_INFO("cpu", "processador para o jogo: \"%s\", %u MHz", g_name, g_mhz);
}

const char *re5_host_cpu_name(void)
{
    if (!__atomic_load_n(&g_done, __ATOMIC_ACQUIRE)) {
        detect();
        __atomic_store_n(&g_done, 1, __ATOMIC_RELEASE);
    }
    return g_name;
}

uint32_t re5_host_cpu_mhz(void)
{
    re5_host_cpu_name();
    return g_mhz;
}
