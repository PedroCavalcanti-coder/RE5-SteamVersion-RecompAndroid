/* port_config.c - re5_port.ini (ver re5/port_config.h). */
#include "re5/port_config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PC_MAX_ENTRIES 128
#define PC_STR 128

typedef struct {
    char section[32];
    char key[64];
    char value[PC_STR];
} pc_entry;

static pc_entry g_entries[PC_MAX_ENTRIES];
static int g_count;
static char g_path[512];

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static pc_entry *find(const char *section, const char *key)
{
    for (int i = 0; i < g_count; i++)
        if (!strcmp(g_entries[i].section, section) && !strcmp(g_entries[i].key, key)) return &g_entries[i];
    return NULL;
}

void re5_port_reset(void) { g_count = 0; }

int re5_port_set(const char *section, const char *key, const char *value)
{
    if (!section || !key || !*section || !*key) return -1;
    pc_entry *e = find(section, key);
    if (!value) {
        if (e) *e = g_entries[--g_count];
        return 0;
    }
    if (strlen(section) >= sizeof g_entries[0].section || strlen(key) >= sizeof g_entries[0].key ||
        strlen(value) >= PC_STR)
        return -1;
    if (!e) {
        if (g_count >= PC_MAX_ENTRIES) return -1;
        e = &g_entries[g_count++];
        strcpy(e->section, section);
        strcpy(e->key, key);
    }
    strcpy(e->value, value);
    return 0;
}

const char *re5_port_get(const char *section, const char *key)
{
    pc_entry *e = section && key ? find(section, key) : NULL;
    return e ? e->value : NULL;
}

int re5_port_get_int(const char *section, const char *key, int def)
{
    const char *v = re5_port_get(section, key);
    if (!v || !*v) return def;
    char *end;
    long n = strtol(v, &end, 10);
    return *end ? def : (int)n;
}

int re5_port_load(const char *path)
{
    g_count = 0;
    g_path[0] = 0;
    if (!path) return -1;
    if (strlen(path) < sizeof g_path) strcpy(g_path, path);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char line[512], section[32] = "";
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#' || *s == ';') continue;
        if (*s == '[') {
            char *close = strchr(s, ']');
            if (!close) continue;
            *close = 0;
            s = trim(s + 1);
            snprintf(section, sizeof section, "%s", s);
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq || !section[0]) continue;
        *eq = 0;
        re5_port_set(section, trim(s), trim(eq + 1));
    }
    fclose(f);
    return 0;
}

int re5_port_save(const char *path)
{
    const char *dst = path ? path : g_path;
    if (!dst || !*dst) return -1;
    char tmp[560];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", dst) >= (int)sizeof tmp) return -1;
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = 1;
    /* uma seção por vez, na ordem em que apareceram */
    for (int i = 0; i < g_count && ok; i++) {
        int seen = 0;
        for (int j = 0; j < i; j++)
            if (!strcmp(g_entries[j].section, g_entries[i].section)) { seen = 1; break; }
        if (seen) continue;
        if (i && fputc('\n', f) == EOF) ok = 0;
        if (fprintf(f, "[%s]\n", g_entries[i].section) < 0) ok = 0;
        for (int j = i; j < g_count; j++)
            if (!strcmp(g_entries[j].section, g_entries[i].section) &&
                fprintf(f, "%s=%s\n", g_entries[j].key, g_entries[j].value) < 0) ok = 0;
    }
    if (fclose(f) != 0) ok = 0;
    if (!ok) { remove(tmp); return -1; }
#if defined(_WIN32)
    remove(dst);   /* rename do C não sobrescreve no Windows */
#endif
    if (rename(tmp, dst) != 0) { remove(tmp); return -1; }
    return 0;
}

int re5_port_fsr_preset_by_name(const char *name, re5_port_fsr_preset *out)
{
    static const struct { const char *n; re5_port_fsr_preset p; } T[] = {
        {"off", {0, 0.0f, 0}}, {"quality", {1, 0.67f, 1}},
        {"balanced", {1, 0.59f, 1}}, {"performance", {1, 0.50f, 1}},
    };
    if (!name || !out) return -1;
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (!strcmp(name, T[i].n)) { *out = T[i].p; return 0; }
    return -1;
}

static int export_env(const char *name, const char *value)
{
    if (getenv(name)) return 0;   /* o ambiente vence */
#if defined(_WIN32)
    return _putenv_s(name, value) == 0;
#else
    return setenv(name, value, 0) == 0;
#endif
}

int re5_port_section_applies(const char *section)
{
#if defined(__ANDROID__)
    return !strcmp(section, "net");
#else
    return !strcmp(section, "net") || !strcmp(section, "fsr") || !strcmp(section, "graphics") || !strcmp(section, "cpu");
#endif
}

int re5_port_apply_env(void)
{
    int n = 0;
    for (int i = 0; i < g_count; i++) {
        const pc_entry *e = &g_entries[i];
        /* Android: vídeo e CPU são do launcher e do menu do jogo. O re5_port.ini costuma vir junto com a pasta copiada do
         * PC, e as chaves dele (RE5_GFX, RE5VK2_LATENCY, a DLL do Windows) mandavam no celular (0.2.2 de 21/12). */
        if (!re5_port_section_applies(e->section)) continue;
        if (!strcmp(e->section, "fsr")) {
            if (strcmp(e->key, "preset")) continue;
            re5_port_fsr_preset p;
            if (re5_port_fsr_preset_by_name(e->value, &p)) continue;
            n += export_env("RE5VK2_FSR", p.on ? "1" : "0");
            if (p.on) {
                char sc[16];
                snprintf(sc, sizeof sc, "%.2f", p.scale);
                n += export_env("RE5VK2_FSR_SCALE", sc);
                n += export_env("RE5VK2_FSR_FILL", p.fill ? "1" : "0");
            }
        } else if (!strcmp(e->section, "graphics") || !strcmp(e->section, "cpu") || !strcmp(e->section, "net")) {
            n += export_env(e->key, e->value);
        }   /* outras seções (ex.: [menu], do menu do jogo) só o port lê */
    }
    return n;
}
