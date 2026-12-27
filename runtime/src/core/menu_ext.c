/*
 * menu_ext.c - integração nativa nos menus do Resident Evil 5:
 *   1. Menu raiz "Opções" (uIdOption00 / top20): 9 itens rolando nos 8 slots nativos,
 *      incluindo "IA Avancada" e "Multiplayer LAN" logo abaixo de "System Settings".
 *   2. Tela dedicada "IA AVANCADA" (layout nativo top30 com barra e setas vermelhas).
 *   3. Tela dedicada "MULTIPLAYER LAN" (layout nativo top30 com edição inline de Nome e IP,
 *      escolha de País/Bandeira, Aceitar Entrada e status/ping ao vivo).
 *   4. Extensão da tela "SYSTEM SETTINGS" (uIdOption06 / top30): mantém os 11 itens gráficos
 *      originais do jogo intactos e acrescenta, na mesma lista rolável e sem redundância,
 *      as opções gráficas e de CPU do port/APK (Limite de FPS, Renderizador, FSR 1.0,
 *      Nitidez RCAS, Quadros em Voo, Compilar Shaders, Modo Paralelo CPU, Threads CPU e Cache).
 */
#include "re5/menu_ext.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "re5/ai_mod.h"
#include "re5/d3d9_bridge.h"
#include "re5/guest_memory.h"
#include "re5/log.h"
#include "re5/port_config.h"
#include "re5/port_tweaks.h"
#include "re5/runtime.h"
#include "re5/steam_lan.h"
#include "re5/vfs.h"
#include "re5/android_sysmenu.h"
/* Este ramo não tem o ajuste ao vivo do vk2 (FSR, quadros em voo): vem com as opções do port no System Settings. Ligadas à
 * força (RE5_MENU_SYS_EXT=1), valem na próxima abertura, pelo re5_port.ini. */
#define re5_vk2_set_fsr(on, scale, sharp, fill) ((void)(on), (void)(scale), (void)(sharp), (void)(fill))
#define re5_vk2_set_latency(n) ((void)(n))

/* ============================================================================
 * 1. OPÇÕES DE IA (re5_menu_ext_*, delegadas a re5/ai_mod.h)
 * ============================================================================ */

static re5_mx_option g_ai_cache[RE5_AI_OPT_COUNT];
static int g_ai_ready;

static void ensure_ai_opts(void)
{
    if (g_ai_ready) return;
    g_ai_ready = 1;
    int n = re5_ai_option_count();
    for (int i = 0; i < n && i < RE5_AI_OPT_COUNT; i++) {
        const re5_ai_option_desc *d = re5_ai_option_info(i);
        memset(&g_ai_cache[i], 0, sizeof g_ai_cache[i]);
        g_ai_cache[i].key = d->key;
        g_ai_cache[i].label = d->label;
        g_ai_cache[i].desc = d->desc;
        g_ai_cache[i].nvalues = d->nvalues;
        for (int v = 0; v < 4; v++) g_ai_cache[i].values[v] = d->values[v];
    }
}

int re5_menu_ext_count(void) { return re5_ai_option_count(); }

const re5_mx_option *re5_menu_ext_option(int row)
{
    ensure_ai_opts();
    return (row >= 0 && row < re5_ai_option_count()) ? &g_ai_cache[row] : NULL;
}

void re5_menu_ext_reset(void)
{
    re5_ai_reset();
    g_ai_ready = 0;
}

int re5_menu_ext_get(int row) { return re5_ai_get(row); }
int re5_menu_ext_set(int row, int value) { return re5_ai_set(row, value); }
int re5_menu_ext_adjust(int row, int dir) { return re5_ai_adjust(row, dir); }
uint32_t re5_menu_ext_arrows(int row) { return re5_ai_arrows(row); }

/* ============================================================================
 * 2. OPÇÕES DO PORT (GRÁFICOS + FSR + RENDERIZADOR + CPU) EM SYSTEM SETTINGS
 * ============================================================================ */

static const re5_mx_option k_sys_opts[RE5_SYS_OPT_COUNT] = {
    [RE5_SYS_OPT_RENDERER] = {
#if defined(_WIN32)
        "RE5_GFX", "Renderizador",
        "Motor grafico do port (aplica ao reiniciar o jogo).",
        3, {"DXVK (Vulkan)", "Vulkan 1.1", "DirectX 9"}
#else
        "RE5_GFX", "Renderizador",
        "Motor grafico do port: Vulkan 1.1 da mais FPS (aplica ao reiniciar).",
        2, {"Vulkan 1.1", "DXVK"}
#endif
    },
    [RE5_SYS_OPT_FSR] = {
        "preset", "FSR 1.0 (Upscaling)",
        "Reescalamento AMD FidelityFX no Vulkan 1.1 (aplica na hora).",
        4, {"Desligado", "Qualidade (67%)", "Equilibrado (59%)", "Performance (50%)"}
    },
    [RE5_SYS_OPT_FSR_SHARP] = {
        "RE5VK2_FSR_SHARP", "Nitidez FSR (RCAS)",
        "Intensidade do filtro de nitidez RCAS do FSR 1.0 no Vulkan 1.1 (aplica na hora).",
        4, {"Media (Padrao)", "Desligada", "Suave", "Forte"}
    },
    [RE5_SYS_OPT_LATENCY] = {
        "RE5VK2_LATENCY", "Quadros em Voo (Vulkan)",
        "1 reduz atraso de controle; 3 prioriza FPS no Vulkan 1.1 (aplica na hora).",
        4, {"Padrao", "1 (Menor Atraso)", "2", "3 (Mais FPS)"}
    },
    [RE5_SYS_OPT_PRECOMPILE] = {
        "RE5VK2_PRECOMPILE", "Compilar Shaders (Vulkan)",
        "Pre-compila shaders no inicio com tela de carregamento (aplica ao reiniciar).",
        3, {"Segundo Plano", "Antes de Entrar", "Desligado"}
    },
    [RE5_SYS_OPT_CPU_LOCK] = {
#if defined(RE5_CALL_NO_SAFEPOINT)
        "RE5_GUEST_LOCK", "Modo Paralelo (CPU)",
        "Threads da CPU rodam em paralelo (sempre ligado nesta compilacao x64).",
        1, {"Ligado (HLE)"}
#else
        "RE5_GUEST_LOCK", "Modo Paralelo (CPU)",
        "Executa threads do jogo em paralelo para muito mais FPS (aplica ao reiniciar).",
        2, {"Ligado (HLE)", "Desligado (Global)"}
#endif
    },
    [RE5_SYS_OPT_CPU_THREADS] = {
        "job_threads", "Threads de Trabalho (CPU)",
        "Workers de fisica, animacao e efeitos do motor (aplica ao reiniciar).",
        8, {"1", "2", "3", "4", "5", "6", "7", "8"}
    },
    [RE5_SYS_OPT_CACHE_CLEAR] = {
        "cache_clear", "Cache de Shaders",
        "Apaga os caches de pipelines Vulkan 1.1 e DXVK imediatamente.",
        2, {"Clique p/ Limpar", "Cache Limpo!"}
    },
};

static int g_sys_loaded;
static int g_sys_vals[RE5_SYS_OPT_COUNT];

#define GUEST_CFG_INI "C:\\Users\\Player\\Documents\\CAPCOM\\RESIDENT EVIL 5\\config.ini"
#define VA_SYS_OBJ    0x012340A4u
#define OFF_JOBTHREAD 0x94u

static int read_config_ini_job_threads(int def_val)
{
    char path[1024];
    if (re5_vfs_resolve(GUEST_CFG_INI, path, sizeof path) != 0) return def_val;
    FILE *f = fopen(path, "rb");
    if (!f) return def_val;
    char line[256];
    int in_cpu = 0, found = def_val;
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '[') {
            in_cpu = strncmp(s, "[CPU]", 5) == 0;
        } else if (in_cpu && strncmp(s, "JobThread=", 10) == 0) {
            int v = atoi(s + 10);
            if (v >= 1 && v <= 8) found = v;
            break;
        }
    }
    fclose(f);
    return found;
}

static void write_config_ini_job_threads(int threads)
{
    char path[1024];
    if (re5_vfs_resolve(GUEST_CFG_INI, path, sizeof path) != 0) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char buf[16384];
    size_t out_len = 0;
    char line[256];
    int in_cpu = 0, replaced = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '[') {
            if (in_cpu && !replaced) {
                int n = snprintf(buf + out_len, sizeof buf - out_len, "JobThread=%d\r\n", threads);
                if (n > 0 && out_len + (size_t)n < sizeof buf) out_len += (size_t)n;
                replaced = 1;
            }
            in_cpu = strncmp(s, "[CPU]", 5) == 0;
        } else if (in_cpu && strncmp(s, "JobThread=", 10) == 0) {
            int n = snprintf(buf + out_len, sizeof buf - out_len, "JobThread=%d\r\n", threads);
            if (n > 0 && out_len + (size_t)n < sizeof buf) out_len += (size_t)n;
            replaced = 1;
            continue;
        }
        size_t ln = strlen(line);
        if (out_len + ln < sizeof buf) {
            memcpy(buf + out_len, line, ln);
            out_len += ln;
        }
    }
    fclose(f);
    if (!replaced) {
        int n = snprintf(buf + out_len, sizeof buf - out_len,
                         "%sJobThread=%d\r\n", in_cpu ? "" : "\r\n[CPU]\r\n", threads);
        if (n > 0 && out_len + (size_t)n < sizeof buf) out_len += (size_t)n;
    }
    f = fopen(path, "wb");
    if (f) {
        fwrite(buf, 1, out_len, f);
        fclose(f);
    }
}

static int clear_shader_caches(void)
{
    static const char *const files[] = {
        "vk2.pcache", "vk2.pcache.tmp", "vk2.shaders",
        "re5.dxvk-cache", "re5dx9.dxvk-cache", "re5dx9.clean.dxvk-cache"
    };
    const char *dirs[3] = {getenv("RE5VK2_CACHE_DIR"), re5_vfs_game_root(), "."};
#if defined(__ANDROID__)
    dirs[2] = SDL_AndroidGetInternalStoragePath();
#endif
    int removed = 0;
    char p[1100];
    for (int d = 0; d < 3; d++) {
        if (!dirs[d] || !*dirs[d]) continue;
        for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
            snprintf(p, sizeof p, "%s/%s", dirs[d], files[i]);
            if (remove(p) == 0) removed++;
        }
    }
    RE5_INFO("menu_ext", "limpeza de cache de shaders solicitada (%d arquivo(s) removido(s))", removed);
    return removed;
}

static const char *cfg_or_env(const char *sec, const char *key)
{
    const char *v = re5_port_get(sec, key);
    if (v && *v) return v;
    v = getenv(key);
    return (v && *v) ? v : NULL;
}

static void ensure_sys_loaded(void)
{
    if (g_sys_loaded) return;
    g_sys_loaded = 1;
    memset(g_sys_vals, 0, sizeof g_sys_vals);

    /* Renderizador */
    {
        const char *gfx = cfg_or_env("graphics", "RE5_GFX");
#if defined(_WIN32)
        const char *dll = cfg_or_env("graphics", "RE5_D3D9_DLL");
        if (gfx && !strcmp(gfx, "vk2")) g_sys_vals[RE5_SYS_OPT_RENDERER] = 1;
        else if (dll && (strstr(dll, "System32") || strstr(dll, "system32"))) g_sys_vals[RE5_SYS_OPT_RENDERER] = 2;
        else g_sys_vals[RE5_SYS_OPT_RENDERER] = 0;
#else
        g_sys_vals[RE5_SYS_OPT_RENDERER] = (gfx && !strcmp(gfx, "dxvk")) ? 1 : 0;
#endif
    }
    /* FSR 1.0 preset */
    {
        const char *p = re5_port_get("fsr", "preset");
        if (p) {
            if (!strcmp(p, "quality")) g_sys_vals[RE5_SYS_OPT_FSR] = 1;
            else if (!strcmp(p, "balanced")) g_sys_vals[RE5_SYS_OPT_FSR] = 2;
            else if (!strcmp(p, "performance")) g_sys_vals[RE5_SYS_OPT_FSR] = 3;
        }
    }
    /* Nitidez FSR (RCAS) */
    {
        const char *sh = cfg_or_env("graphics", "RE5VK2_FSR_SHARP");
        if (sh) {
            if (!strcmp(sh, "0") || !strcmp(sh, "0.0")) g_sys_vals[RE5_SYS_OPT_FSR_SHARP] = 1;
            else if (!strcmp(sh, "0.3") || !strcmp(sh, "0.30")) g_sys_vals[RE5_SYS_OPT_FSR_SHARP] = 2;
            else if (!strcmp(sh, "0.85")) g_sys_vals[RE5_SYS_OPT_FSR_SHARP] = 3;
        }
    }
    /* Quadros em Voo */
    {
        const char *lt = cfg_or_env("graphics", "RE5VK2_LATENCY");
        if (lt) {
            int n = atoi(lt);
            if (n >= 1 && n <= 3) g_sys_vals[RE5_SYS_OPT_LATENCY] = n;
        }
    }
    /* Pré-compilação de shaders */
    {
        const char *pc = cfg_or_env("graphics", "RE5VK2_PRECOMPILE");
        if (pc) {
            if (!strcmp(pc, "wait")) g_sys_vals[RE5_SYS_OPT_PRECOMPILE] = 1;
            else if (!strcmp(pc, "0")) g_sys_vals[RE5_SYS_OPT_PRECOMPILE] = 2;
        }
    }
    /* Modo paralelo CPU */
#if !defined(RE5_CALL_NO_SAFEPOINT)
    {
        const char *lk = cfg_or_env("cpu", "RE5_GUEST_LOCK");
        if (lk && !strcmp(lk, "global")) g_sys_vals[RE5_SYS_OPT_CPU_LOCK] = 1;
    }
#endif
    /* Threads de trabalho (CPU.JobThread) */
    {
        int jt = re5_port_get_int("port_cpu", "job_threads", 0);
        if (jt < 1 || jt > 8) jt = read_config_ini_job_threads(4);
        if (jt < 1) jt = 1;
        if (jt > 8) jt = 8;
        g_sys_vals[RE5_SYS_OPT_CPU_THREADS] = jt - 1;
    }
    g_sys_vals[RE5_SYS_OPT_CACHE_CLEAR] = 0;
}

int re5_sys_ext_count(void) { return RE5_SYS_OPT_COUNT; }

const re5_mx_option *re5_sys_ext_option(int row)
{
    return (row >= 0 && row < RE5_SYS_OPT_COUNT) ? &k_sys_opts[row] : NULL;
}

void re5_sys_ext_reset(void) { g_sys_loaded = 0; }

int re5_sys_ext_get(int row)
{
    if (row < 0 || row >= RE5_SYS_OPT_COUNT) return 0;
    ensure_sys_loaded();
    return g_sys_vals[row];
}

int re5_sys_ext_set(int row, int value)
{
    if (row < 0 || row >= RE5_SYS_OPT_COUNT) return 0;
    ensure_sys_loaded();
    int maxv = k_sys_opts[row].nvalues - 1;
    if (value < 0) value = 0;
    if (value > maxv) value = maxv;

    if (row == RE5_SYS_OPT_CACHE_CLEAR) {
        if (value == 1) {
            clear_shader_caches();
            g_sys_vals[row] = 1;
            return 1;
        }
        g_sys_vals[row] = 0;
        return 0;
    }

    if (g_sys_vals[row] == value) return 0;
    g_sys_vals[row] = value;

    switch ((re5_sys_opt_id)row) {
    case RE5_SYS_OPT_RENDERER:
#if defined(_WIN32)
        if (value == 0) {
            re5_port_set("graphics", "RE5_GFX", "dxvk");
            re5_port_set("graphics", "RE5_D3D9_DLL", NULL);
        } else if (value == 1) {
            re5_port_set("graphics", "RE5_GFX", "vk2");
            re5_port_set("graphics", "RE5_D3D9_DLL", NULL);
        } else {
            const char *win = getenv("WINDIR");
            char dll[260];
            snprintf(dll, sizeof dll, "%s\\System32\\d3d9.dll", (win && *win) ? win : "C:\\Windows");
            re5_port_set("graphics", "RE5_GFX", "dxvk");
            re5_port_set("graphics", "RE5_D3D9_DLL", dll);
        }
#else
        re5_port_set("graphics", "RE5_GFX", value == 1 ? "dxvk" : "vk2");
#endif
        break;
    case RE5_SYS_OPT_FSR: {
        static const char *const k_presets[4] = {"off", "quality", "balanced", "performance"};
        re5_port_set("fsr", "preset", k_presets[value]);
        re5_port_fsr_preset p;
        if (re5_port_fsr_preset_by_name(k_presets[value], &p) == 0)
            re5_vk2_set_fsr(p.on, p.scale, -1.0f, p.fill);
        break;
    }
    case RE5_SYS_OPT_FSR_SHARP: {
        static const char *const k_sh[4] = {NULL, "0", "0.3", "0.85"};
        static const float k_shf[4] = {0.6f, 0.0f, 0.3f, 0.85f};
        re5_port_set("graphics", "RE5VK2_FSR_SHARP", k_sh[value]);
        re5_vk2_set_fsr(-1, -1.0f, k_shf[value], -1);
        break;
    }
    case RE5_SYS_OPT_LATENCY: {
        static const char *const k_lt[4] = {NULL, "1", "2", "3"};
        re5_port_set("graphics", "RE5VK2_LATENCY", k_lt[value]);
        re5_vk2_set_latency(value);
        break;
    }
    case RE5_SYS_OPT_PRECOMPILE: {
        static const char *const k_pc[3] = {NULL, "wait", "0"};
        re5_port_set("graphics", "RE5VK2_PRECOMPILE", k_pc[value]);
        break;
    }
    case RE5_SYS_OPT_CPU_LOCK:
#if !defined(RE5_CALL_NO_SAFEPOINT)
        re5_port_set("cpu", "RE5_GUEST_LOCK", value == 1 ? "global" : "hle");
#endif
        break;
    case RE5_SYS_OPT_CPU_THREADS: {
        int jt = value + 1;
        char b[8];
        snprintf(b, sizeof b, "%d", jt);
        re5_port_set("port_cpu", "job_threads", b);
        write_config_ini_job_threads(jt);
        break;
    }
    default:
        break;
    }

    re5_port_save(NULL);
    RE5_INFO("menu_ext", "System Settings [Port]: %s = %s",
             k_sys_opts[row].label, k_sys_opts[row].values[value]);
    return 1;
}

int re5_sys_ext_adjust(int row, int dir)
{
    if (row < 0 || row >= RE5_SYS_OPT_COUNT || dir == 0) return 0;
    if (row == RE5_SYS_OPT_CACHE_CLEAR) return dir > 0 ? re5_sys_ext_set(row, 1) : 0;
    int cur = re5_sys_ext_get(row);
    return re5_sys_ext_set(row, cur + (dir > 0 ? 1 : -1));
}

uint32_t re5_sys_ext_arrows(int row)
{
    if (row < 0 || row >= RE5_SYS_OPT_COUNT) return 0u;
    if (row == RE5_SYS_OPT_CACHE_CLEAR) return re5_sys_ext_get(row) == 0 ? 2u : 0u;
    int v = re5_sys_ext_get(row);
    uint32_t m = 0u;
    if (v > 0) m |= 1u;
    if (v + 1 < k_sys_opts[row].nvalues) m |= 2u;
    return m;
}

/* ============================================================================
 * 3. PAINEL NATIVO DE REDE / MULTIPLAYER LAN + EDIÇÃO INLINE (NOME E IP)
 * ============================================================================ */

typedef struct { const char *code, *name; } net_country;
/* Nomes sem acentos UTF-8 multibyte para renderizar perfeitamente na fonte nativa do RE5 (0x00A17500). */
static const net_country k_net_countries[] = {
    {"BR", "Brasil"}, {"PT", "Portugal"}, {"US", "Estados Unidos"}, {"AO", "Angola"}, {"MZ", "Mocambique"},
    {"CV", "Cabo Verde"}, {"AR", "Argentina"}, {"BO", "Bolivia"}, {"CL", "Chile"}, {"CO", "Colombia"},
    {"EC", "Equador"}, {"MX", "Mexico"}, {"PY", "Paraguai"}, {"PE", "Peru"}, {"UY", "Uruguai"},
    {"VE", "Venezuela"}, {"CA", "Canada"}, {"GB", "Reino Unido"}, {"IE", "Irlanda"}, {"ES", "Espanha"},
    {"FR", "Franca"}, {"DE", "Alemanha"}, {"IT", "Italia"}, {"NL", "Holanda"}, {"BE", "Belgica"},
    {"CH", "Suica"}, {"AT", "Austria"}, {"SE", "Suecia"}, {"NO", "Noruega"}, {"DK", "Dinamarca"},
    {"FI", "Finlandia"}, {"PL", "Polonia"}, {"CZ", "Tchequia"}, {"RU", "Russia"}, {"UA", "Ucrania"},
    {"TR", "Turquia"}, {"GR", "Grecia"}, {"IL", "Israel"}, {"SA", "Arabia Saudita"}, {"AE", "Emirados Arabes"},
    {"EG", "Egito"}, {"MA", "Marrocos"}, {"NG", "Nigeria"}, {"ZA", "Africa do Sul"}, {"IN", "India"},
    {"CN", "China"}, {"HK", "Hong Kong"}, {"TW", "Taiwan"}, {"JP", "Japao"}, {"KR", "Coreia do Sul"},
    {"PH", "Filipinas"}, {"ID", "Indonesia"}, {"MY", "Malasia"}, {"SG", "Singapura"}, {"TH", "Tailandia"},
    {"VN", "Vietna"}, {"AU", "Australia"}, {"NZ", "Nova Zelandia"},
};
#define N_NET_COUNTRIES ((int)(sizeof k_net_countries / sizeof k_net_countries[0]))

#define NET_HOSTS_MAX 63

static int g_net_ready;
static int g_net_lan_on = 1;
static int g_net_auto_accept;
#if defined(__ANDROID__)
static int g_net_bt_on = 1;
#endif
static char g_net_name[RE5_LAN_MAX_NAME_LEN + 1];
static char g_net_cc[4];
static char g_net_hosts[NET_HOSTS_MAX + 1];

static int  g_net_edit_row = -1;     /* -1 = nenhum, RE5_NET_OPT_NAME ou RE5_NET_OPT_HOSTS */
static char g_net_edit_buf[NET_HOSTS_MAX + 1];
static char g_net_feedback[96];
static int  g_net_pending_sfx;       /* 1 = confirmar, -1 = erro/cancelar */
static int  g_net_edit_cooldown;     /* evita que Enter/ESC ao sair da digitação feche o painel no mesmo pulso */

static int find_country_idx(const char *cc)
{
    for (int i = 0; i < N_NET_COUNTRIES; i++)
        if (!strcmp(k_net_countries[i].code, cc)) return i;
    return 0;
}

static void net_sync_from_runtime(void)
{
    g_net_ready = 1;
    const char *off = cfg_or_env("net", "RE5_LAN_OFF");
    g_net_lan_on = !(off && *off && *off != '0');

    const char *aa = re5_port_get("net", "RE5_LAN_AUTO_ACCEPT");
    if (aa && *aa) g_net_auto_accept = (*aa != '0');
    else g_net_auto_accept = steam_lan_get_auto_accept();

#if defined(__ANDROID__)
    const char *bt = cfg_or_env("net", "RE5_BT_OFF");
    g_net_bt_on = !(bt && *bt && *bt != '0');
#endif

    const char *nm = steam_lan_get_local_name();
    snprintf(g_net_name, sizeof g_net_name, "%s", (nm && *nm) ? nm : "Player");
    steam_lan_get_local_country(g_net_cc);
    if (!g_net_cc[0]) strcpy(g_net_cc, "BR");
    steam_lan_get_manual_hosts(g_net_hosts, sizeof g_net_hosts);
    g_net_feedback[0] = 0;
}

static void ensure_net_ready(void)
{
    if (!g_net_ready) net_sync_from_runtime();
}

static void net_text_input(int on)
{
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return;
    if (on) SDL_StartTextInput();
    else SDL_StopTextInput();
}

void re5_net_ext_reset(void)
{
    if (g_net_edit_row >= 0) net_text_input(0);
    g_net_edit_row = -1;
    g_net_ready = 0;
    g_net_feedback[0] = 0;
    g_net_edit_cooldown = 0;
}

int re5_net_ext_count(void) { return RE5_NET_OPT_COUNT; }
int re5_net_ext_is_editing(void) { return g_net_edit_row >= 0; }

void re5_net_ext_cancel_edit(void)
{
    if (g_net_edit_row >= 0) {
        g_net_edit_row = -1;
        g_net_feedback[0] = 0;
        net_text_input(0);
        g_net_pending_sfx = -1;
        g_net_edit_cooldown = 2;
    }
}

static int net_commit_edit(void)
{
    int row = g_net_edit_row;
    if (row < 0) return 0;

    /* Remove espaços nas pontas */
    char *s = g_net_edit_buf;
    while (*s == ' ') s++;
    size_t len = strlen(s);
    while (len > 0 && s[len - 1] == ' ') s[--len] = 0;

    if (row == RE5_NET_OPT_NAME) {
        if (!*s) {
            snprintf(g_net_feedback, sizeof g_net_feedback, "O nome nao pode ficar vazio (ESC cancela).");
            g_net_pending_sfx = -1;
            return 0;
        }
        if (!steam_lan_set_profile(s, g_net_cc)) {
            snprintf(g_net_feedback, sizeof g_net_feedback, "Nome invalido.");
            g_net_pending_sfx = -1;
            return 0;
        }
        snprintf(g_net_name, sizeof g_net_name, "%s", s);
        snprintf(g_net_feedback, sizeof g_net_feedback, "Nome atualizado para \"%s\"!", g_net_name);
    } else if (row == RE5_NET_OPT_HOSTS) {
        int n = steam_lan_set_manual_hosts(s);
        if (*s && n == 0) {
            snprintf(g_net_feedback, sizeof g_net_feedback, "IP invalido! Use formato ex.: 192.168.0.10 (ESC cancela).");
            g_net_pending_sfx = -1;
            return 0;
        }
        steam_lan_get_manual_hosts(g_net_hosts, sizeof g_net_hosts);
        if (g_net_hosts[0])
            snprintf(g_net_feedback, sizeof g_net_feedback, "IP direto salvo: %s", g_net_hosts);
        else
            snprintf(g_net_feedback, sizeof g_net_feedback, "Busca direta limpa: usando descoberta automatica LAN.");
    }

    g_net_edit_row = -1;
    net_text_input(0);
    g_net_pending_sfx = 1;
    g_net_edit_cooldown = 2;
    re5_port_save(NULL);
    return 1;
}

static void net_append_chars(const char *txt)
{
    if (g_net_edit_row < 0 || !txt) return;
    size_t max_len = (g_net_edit_row == RE5_NET_OPT_NAME) ? RE5_LAN_MAX_NAME_LEN : NET_HOSTS_MAX;
    size_t n = strlen(g_net_edit_buf);
    for (; *txt && n < max_len; txt++) {
        unsigned char ch = (unsigned char)*txt;
        if (g_net_edit_row == RE5_NET_OPT_NAME) {
            if (ch >= 0x20 && ch < 0x7F && ch != '#') {
                g_net_edit_buf[n++] = (char)ch;
                g_net_edit_buf[n] = 0;
            }
        } else if (g_net_edit_row == RE5_NET_OPT_HOSTS) {
            if ((ch >= '0' && ch <= '9') || ch == '.' || ch == ',' || ch == ':') {
                g_net_edit_buf[n++] = (char)ch;
                g_net_edit_buf[n] = 0;
            }
        }
    }
}

int re5_menu_ext_sdl_event(const void *sdl_event)
{
    if (g_net_edit_row < 0 || !sdl_event) return 0;
    const SDL_Event *e = (const SDL_Event *)sdl_event;

    if (e->type == SDL_TEXTINPUT) {
        net_append_chars(e->text.text);
        return 1;
    }
    if (e->type == SDL_KEYUP) {
        return 1;
    }
    if (e->type == SDL_KEYDOWN) {
        SDL_Scancode sc = e->key.keysym.scancode;
        int ctrl = (e->key.keysym.mod & KMOD_CTRL) != 0;
        if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_AC_BACK) {
            re5_net_ext_cancel_edit();
        } else if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) {
            net_commit_edit();
        } else if (sc == SDL_SCANCODE_BACKSPACE) {
            size_t n = strlen(g_net_edit_buf);
            if (n > 0) g_net_edit_buf[n - 1] = 0;
        } else if (sc == SDL_SCANCODE_DELETE) {
            g_net_edit_buf[0] = 0;
        } else if (ctrl && sc == SDL_SCANCODE_V) {
            if (SDL_HasClipboardText()) {
                char *clip = SDL_GetClipboardText();
                if (clip) {
                    net_append_chars(clip);
                    SDL_free(clip);
                }
            }
        }
        return 1;
    }
    return 0;
}

const char *re5_net_ext_label(int row)
{
    switch ((re5_net_opt_id)row) {
    case RE5_NET_OPT_ENABLED:     return "Multiplayer LAN";
    case RE5_NET_OPT_NAME:        return "Nome do Jogador";
    case RE5_NET_OPT_COUNTRY:     return "Pais / Bandeira";
    case RE5_NET_OPT_HOSTS:       return "IP do Host (Direto)";
    case RE5_NET_OPT_AUTO_ACCEPT: return "Aceitar Entrada";
#if defined(__ANDROID__)
    case RE5_NET_OPT_BLUETOOTH:   return "Conexao Bluetooth";
#endif
    case RE5_NET_OPT_STATUS:      return "Meu ID / IP Local";
    default:                      return "";
    }
}

void re5_net_ext_value(int row, char *out, size_t cap)
{
    if (!out || !cap) return;
    ensure_net_ready();
    int blink = ((SDL_WasInit(SDL_INIT_TIMER) ? SDL_GetTicks() : 0u) / 400u) & 1u;

    if (g_net_edit_row == row) {
        const char *vis = g_net_edit_buf;
        size_t len = strlen(vis);
        /* Janela deslizante caso o usuário digite múltiplos IPs longos (> 18 chars) */
        if (len > 18) vis += (len - 18);
        snprintf(out, cap, "[ %s%c ]", vis, blink ? '_' : ' ');
        return;
    }

    switch ((re5_net_opt_id)row) {
    case RE5_NET_OPT_ENABLED:
        snprintf(out, cap, "%s", g_net_lan_on ? "Ligado" : "Desligado");
        break;
    case RE5_NET_OPT_NAME:
        snprintf(out, cap, "%s", g_net_name);
        break;
    case RE5_NET_OPT_COUNTRY: {
        int idx = find_country_idx(g_net_cc);
        snprintf(out, cap, "%s - %s", k_net_countries[idx].code, k_net_countries[idx].name);
        break;
    }
    case RE5_NET_OPT_HOSTS:
        if (!g_net_hosts[0]) {
            snprintf(out, cap, "Automatico (LAN)");
        } else if (strlen(g_net_hosts) > 20) {
            snprintf(out, cap, "%.17s...", g_net_hosts);
        } else {
            snprintf(out, cap, "%s", g_net_hosts);
        }
        break;
    case RE5_NET_OPT_AUTO_ACCEPT:
        snprintf(out, cap, "%s", g_net_auto_accept ? "Automatico" : "Perguntar (F10/F11)");
        break;
#if defined(__ANDROID__)
    case RE5_NET_OPT_BLUETOOTH:
        snprintf(out, cap, "%s", g_net_bt_on ? "Ligado" : "Desligado");
        break;
#endif
    case RE5_NET_OPT_STATUS: {
        re5_lan_status st;
        memset(&st, 0, sizeof st);
        steam_lan_get_status(&st);
        uint32_t short_id = (uint32_t)(st.local_id & 0xFFFFFFFFu);
        if (short_id)
            snprintf(out, cap, "#%u | %s", short_id, st.local_ip[0] ? st.local_ip : "127.0.0.1");
        else
            snprintf(out, cap, "%s", g_net_lan_on ? "Aguardando SteamAPI" : "Desligado");
        break;
    }
    default:
        out[0] = 0;
        break;
    }
}

void re5_net_ext_desc(int row, char *out, size_t cap)
{
    if (!out || !cap) return;
    ensure_net_ready();

    if (g_net_edit_row == RE5_NET_OPT_NAME) {
        snprintf(out, cap, "Digite o nome (Ctrl+V cola, Backspace apaga, Enter salva, ESC cancela).");
        return;
    }
    if (g_net_edit_row == RE5_NET_OPT_HOSTS) {
        snprintf(out, cap, "Digite o IP do host ex. 192.168.0.10 (Delete limpa, Ctrl+V cola, Enter salva).");
        return;
    }
    if (g_net_feedback[0] && (row == RE5_NET_OPT_NAME || row == RE5_NET_OPT_HOSTS)) {
        snprintf(out, cap, "%s", g_net_feedback);
        return;
    }

    switch ((re5_net_opt_id)row) {
    case RE5_NET_OPT_ENABLED:
        snprintf(out, cap, "Liga ou desliga busca e anuncio de salas cooperativas na rede (aplica ao reiniciar).");
        break;
    case RE5_NET_OPT_NAME:
        snprintf(out, cap, "Clique ou aperte Direita/Espaco para editar seu nome (Enter/A salva o painel).");
        break;
    case RE5_NET_OPT_COUNTRY:
        snprintf(out, cap, "Bandeira exibida nas salas cooperativas (aplica na hora).");
        break;
    case RE5_NET_OPT_HOSTS:
        if (g_net_hosts[0])
            snprintf(out, cap, "IPs ativos: %s (Clique/Direita edita, Delete limpa, Enter/A salva).", g_net_hosts);
        else
            snprintf(out, cap, "Clique ou aperte Direita/Espaco para informar IP direto (Radmin, Tailscale ou VPN).");
        break;
    case RE5_NET_OPT_AUTO_ACCEPT:
        snprintf(out, cap, "Define se pedidos para entrar na sua sala entram direto ou pedem F10/F11.");
        break;
#if defined(__ANDROID__)
    case RE5_NET_OPT_BLUETOOTH:
        snprintf(out, cap, "Permite coop direto via Bluetooth entre aparelhos pareados (aplica ao reiniciar).");
        break;
#endif
    case RE5_NET_OPT_STATUS: {
        re5_lan_status st;
        memset(&st, 0, sizeof st);
        steam_lan_get_status(&st);
        if (st.in_lobby && st.member_count >= 2) {
            int ping = st.members[0].is_local ? st.members[1].rtt_ms : st.members[0].rtt_ms;
            if (ping >= 0)
                snprintf(out, cap, "Em sala coop (%d/%d) | Porta UDP %u | Ping parceiro: %d ms.",
                         st.member_count, st.max_members, (unsigned)st.p2p_port, ping);
            else
                snprintf(out, cap, "Em sala coop (%d/%d) | Porta UDP %u | Medindo ping...",
                         st.member_count, st.max_members, (unsigned)st.p2p_port);
        } else {
            snprintf(out, cap, "Porta UDP P2P: %u | Salas encontradas na rede: %d.",
                     (unsigned)st.p2p_port, st.lobbies_seen);
        }
        break;
    }
    default:
        out[0] = 0;
        break;
    }
}

uint32_t re5_net_ext_arrows(int row)
{
    ensure_net_ready();
    if (g_net_edit_row == row) return 0u;
    switch ((re5_net_opt_id)row) {
    case RE5_NET_OPT_ENABLED:     return g_net_lan_on ? 1u : 2u;
    case RE5_NET_OPT_NAME:        return 2u; /* seta direita abre edição inline de texto */
    case RE5_NET_OPT_COUNTRY:     return 3u;
    case RE5_NET_OPT_HOSTS:       return 2u; /* seta direita abre edição inline de IP */
    case RE5_NET_OPT_AUTO_ACCEPT: return g_net_auto_accept ? 1u : 2u;
#if defined(__ANDROID__)
    case RE5_NET_OPT_BLUETOOTH:   return g_net_bt_on ? 1u : 2u;
#endif
    default:                      return 0u; /* Status informativo */
    }
}

int re5_net_ext_adjust(int row, int dir)
{
    if (dir == 0 || g_net_edit_row >= 0) return 0;
    ensure_net_ready();
    g_net_feedback[0] = 0;

    switch ((re5_net_opt_id)row) {
    case RE5_NET_OPT_ENABLED: {
        int next = dir > 0 ? 1 : 0;
        if (next == g_net_lan_on) return 0;
        g_net_lan_on = next;
        re5_port_set("net", "RE5_LAN_OFF", g_net_lan_on ? NULL : "1");
        re5_port_save(NULL);
        return 1;
    }
    case RE5_NET_OPT_NAME:
    case RE5_NET_OPT_HOSTS:
        return dir > 0 ? re5_net_ext_activate(row) : 0;
    case RE5_NET_OPT_COUNTRY: {
        int idx = find_country_idx(g_net_cc);
        idx = (idx + (dir > 0 ? 1 : -1) + N_NET_COUNTRIES) % N_NET_COUNTRIES;
        snprintf(g_net_cc, sizeof g_net_cc, "%s", k_net_countries[idx].code);
        steam_lan_set_profile(g_net_name, g_net_cc);
        return 1;
    }
    case RE5_NET_OPT_AUTO_ACCEPT: {
        int next = dir > 0 ? 1 : 0;
        if (next == g_net_auto_accept) return 0;
        g_net_auto_accept = next;
        steam_lan_set_auto_accept(g_net_auto_accept);
        re5_port_set("net", "RE5_LAN_AUTO_ACCEPT", g_net_auto_accept ? "1" : NULL);
        re5_port_save(NULL);
        return 1;
    }
#if defined(__ANDROID__)
    case RE5_NET_OPT_BLUETOOTH: {
        int next = dir > 0 ? 1 : 0;
        if (next == g_net_bt_on) return 0;
        g_net_bt_on = next;
        re5_port_set("net", "RE5_BT_OFF", g_net_bt_on ? NULL : "1");
        re5_port_save(NULL);
        return 1;
    }
#endif
    default:
        return 0;
    }
}

int re5_net_ext_activate(int row)
{
    ensure_net_ready();
    if (g_net_edit_row >= 0) {
        return net_commit_edit();
    }
    g_net_feedback[0] = 0;
    if (row == RE5_NET_OPT_NAME) {
        g_net_edit_row = RE5_NET_OPT_NAME;
        snprintf(g_net_edit_buf, sizeof g_net_edit_buf, "%s", g_net_name);
        net_text_input(1);
        return 1;
    }
    if (row == RE5_NET_OPT_HOSTS) {
        g_net_edit_row = RE5_NET_OPT_HOSTS;
        snprintf(g_net_edit_buf, sizeof g_net_edit_buf, "%s", g_net_hosts);
        net_text_input(1);
        return 1;
    }
    if (row == RE5_NET_OPT_ENABLED) return re5_net_ext_adjust(row, g_net_lan_on ? -1 : 1);
    if (row == RE5_NET_OPT_COUNTRY) return re5_net_ext_adjust(row, 1);
    if (row == RE5_NET_OPT_AUTO_ACCEPT) return re5_net_ext_adjust(row, g_net_auto_accept ? -1 : 1);
#if defined(__ANDROID__)
    if (row == RE5_NET_OPT_BLUETOOTH) return re5_net_ext_adjust(row, g_net_bt_on ? -1 : 1);
#endif
    return 0;
}

/* ============================================================================
 * 3B. AJUSTES DO PORT (CAMERA DA SHEVA, MIRA/LASER E FILTRO DE COR)
 * ============================================================================ */

static const re5_mx_option k_tweaks_opts[RE5_TWK_OPT_COUNT] = {
    [RE5_TWK_OPT_SHEVA_CAM] = {
        "camera_sheva", "Camera da Sheva",
        "Troca a camera da Sheva para o ombro direito (padrao do port) ou mantem a esquerda.",
        2, {"Esquerda (Original)", "Direita (Padrao)"}
    },
    [RE5_TWK_OPT_RETICLE_MODE] = {
        "reticle_mode", "Tipo de Mira",
        "Escolhe entre padrao do jogo, sempre laser 3D, sempre mira (cruz) ou oculta.",
        4, {"Padrao do Jogo", "Sempre Laser", "Sempre Mira (Cruz)", "Oculta (Imersivo)"}
    },
    [RE5_TWK_OPT_LASER_COLOR] = {
        "laser_color", "Cor do Laser",
        "Personaliza a cor do feixe e do ponto 3D da mira laser (inclui ciclo RGB).",
        7, {"Vermelho (Original)", "Verde", "Azul / Ciano", "Amarelo / Ouro", "Roxo / Neon", "Branco", "Ciclo RGB"}
    },
    [RE5_TWK_OPT_COLOR_FILTER] = {
        "color_filter", "Filtro de Cor",
        "Aplica filtro amarelo quente, mantem o original ou remove o filtro verde das fases.",
        4, {"Original do Jogo", "Filtro Amarelo", "Sem Filtro (Limpo)", "Sem Filtro (Total)"}
    },
};

int re5_tweaks_ext_count(void) { return RE5_TWK_OPT_COUNT; }

const re5_mx_option *re5_tweaks_ext_option(int row)
{
    return (row >= 0 && row < RE5_TWK_OPT_COUNT) ? &k_tweaks_opts[row] : NULL;
}

void re5_tweaks_ext_reset(void)
{
    re5_port_tweaks_init();
}

int re5_tweaks_ext_get(int row)
{
    const re5_port_tweaks_cfg *cfg = re5_port_tweaks_get();
    switch ((re5_tweaks_opt_id)row) {
    case RE5_TWK_OPT_SHEVA_CAM:    return cfg->camera_sheva;
    case RE5_TWK_OPT_RETICLE_MODE: return cfg->reticle_mode;
    case RE5_TWK_OPT_LASER_COLOR:  return cfg->laser_color;
    case RE5_TWK_OPT_COLOR_FILTER: return cfg->color_filter;
    default: return 0;
    }
}

int re5_tweaks_ext_set(int row, int value)
{
    if (row < 0 || row >= RE5_TWK_OPT_COUNT) return 0;
    int maxv = k_tweaks_opts[row].nvalues - 1;
    if (value < 0) value = 0;
    if (value > maxv) value = maxv;
    re5_port_tweaks_cfg cfg = *re5_port_tweaks_get();
    int prev = re5_tweaks_ext_get(row);
    if (prev == value) return 0;
    switch ((re5_tweaks_opt_id)row) {
    case RE5_TWK_OPT_SHEVA_CAM:    cfg.camera_sheva = value; break;
    case RE5_TWK_OPT_RETICLE_MODE: cfg.reticle_mode = value; break;
    case RE5_TWK_OPT_LASER_COLOR:  cfg.laser_color  = value; break;
    case RE5_TWK_OPT_COLOR_FILTER: cfg.color_filter = value; break;
    default: return 0;
    }
    re5_port_tweaks_set(&cfg);
    re5_port_tweaks_sync_ini();
    re5_port_save(NULL);
    return 1;
}

int re5_tweaks_ext_adjust(int row, int dir)
{
    if (dir == 0 || row < 0 || row >= RE5_TWK_OPT_COUNT) return 0;
    return re5_tweaks_ext_set(row, re5_tweaks_ext_get(row) + (dir > 0 ? 1 : -1));
}

uint32_t re5_tweaks_ext_arrows(int row)
{
    if (row < 0 || row >= RE5_TWK_OPT_COUNT) return 0u;
    int v = re5_tweaks_ext_get(row);
    int maxv = k_tweaks_opts[row].nvalues - 1;
    return (v > 0 ? 1u : 0u) | (v < maxv ? 2u : 0u);
}

/* ============================================================================
 * 4. COLA COM O GUEST (uIdOption00 / top20 + uIdOption06 / top30)
 * ============================================================================ */

enum {
    SUB_NONE   = 0, /* System Settings original + linhas gráficas/CPU do port */
    SUB_AI     = 1, /* Tela dedicada IA AVANCADA */
    SUB_NET    = 2, /* Tela dedicada MULTIPLAYER LAN */
    SUB_TWEAKS = 3  /* Tela dedicada AJUSTES DO PORT */
};

#define OFF_STATE      0x14u
#define OFF_GUI_ID     0x2Cu
#define OFF_PLAYER     0x34u
#define OFF_FLASH      0x3Du
#define OFF_CLOSING    0x3Eu
#define OFF_TIMER      0x44u
#define OFF_SEL        0x48u
#define OFF_SCROLL     0x50u
#define OFF_GUI_RST    0x12Cu
#define OFF_PAD        0x188u
#define OFF_INGAME     0x18Cu
#define OFF_CONFIRM    0x190u   /* em uIdOption00: 1 = Default, 2 = Benchmark */
#define OFF_BENCH_SEL  0x198u
#define OFF_OPT06_MODE 0x2C4u   /* em uIdOption06: 0 = lista, 1 = contagem de confirmação */

/* 10 itens do menu raiz Opções (rolando nos 8 slots visíveis do top20):
 * 0..5 = submenus originais (5 = System Settings), 6 = Ajustes do Port,
 * 7 = IA Avancada, 8 = Multiplayer LAN, 9 = Default */
#define OPT00_VISIBLE_ROWS 8
#define OPT00_TOTAL_ITEMS  10
#define OPT00_ITEM_SYS     5
#define OPT00_ITEM_TWEAKS  6
#define OPT00_ITEM_AI      7
#define OPT00_ITEM_NET     8
#define OPT00_ITEM_DEFAULT 9

#define OPT06_VISIBLE_ROWS 7
#define OPT06_BAR_REF_ID   0x08BEu
#define OPT00_BAR_REF_ID   0x08A6u
#define TITLE_Y            0x0060
#define DESC_Y             0x020D
#define F32_ONE            0x3F800000u
#define F32_TITLE_SCALE    0x3FA00000u /* 1.25f (45px) */

#define VA_FN_PRESSED      0x009E3420u
#define VA_FN_HELD         0x009E3480u
#define VA_FN_KEY_DOWN     0x00799B90u /* thiscall [inp] (vk, 0) -> tecla física recém-apertada */
#define VA_FN_GUI_ANIM     0x00A22C00u
#define VA_FN_GUI_TICK     0x009E3780u
#define VA_FN_GUI_BEGIN    0x009E3840u
#define VA_FN_MOUSE_UPD    0x00A22DF0u
#define VA_FN_MOUSE_CLR    0x00A22E70u
#define VA_FN_MOUSE_HOVER  0x00A22FC0u
#define VA_FN_MOUSE_BTN    0x007B5620u
#define VA_FN_MOUSE_ROW    0x007B5750u
#define VA_FN_MOUSE_WHEEL  0x007B59B0u
#define VA_FN_CANCEL_CHK   0x00A22F70u
#define VA_FN_ROW_DISABLED 0x00A23090u
#define VA_FN_STRING       0x00A17500u
#define VA_FN_MSG_LABEL    0x00A17660u
#define VA_FN_MSG_DESC     0x00A17CF0u
#define VA_FN_ROW_COLOR    0x00A17350u
#define VA_FN_FADE_ALPHA   0x00A172E0u
#define VA_FN_FADE_READY   0x00A172D0u
#define VA_FN_TITLE        0x00A17D40u
#define VA_FN_BAR_DIV      0x009E4DA0u
#define VA_FN_RED_BAR      0x00A17E90u
#define VA_FN_RED_ARROWS   0x00A176A0u
#define VA_FN_SCROLL_ARR   0x009E4D20u
#define VA_FN_BACK_HINT    0x00A18130u
#define VA_FN_OPEN_SUB     0x00A177E0u
#define VA_FN_SND_OPEN     0x009E4A40u
#define VA_FN_SND_CANCEL   0x009E4A50u
#define VA_FN_SND_MOVE     0x009E4AA0u
#define VA_FN_SND_VALUE    0x009E4AB0u
#define VA_FN_SND_DENY     0x009E4AC0u
#define VA_FN_DRAW_OPT00   0x00A280C0u
#define VA_FN_DRAW_OPT06   0x00A296C0u
#define VA_FN_OPT06_CTOR   0x00A23890u
#define VA_FN_IS_VAL_OK    0x00A23980u
#define VA_FN_GET_OPT_STR  0x0077E8E0u
#define VA_FN_IS_PAD       0x00799AF0u

#define VA_HEAP_MGR        0x011AF294u
#define VA_INPUT_OBJ       0x01249C40u
#define VA_MOUSE_OBJ       0x011B20C4u
#define VA_FLASH_DUR       0x010BCA6Cu
#define OFF_CONFIRM_MASK   0x5B4u
#define OFF_MOUSE_PLAYER   0x614u
#define VA_OPT00_Y_TABLE   0x0112C170u
#define VA_OPT00_BAR_TBL   0x0112C150u
#define VA_OPT00_LBL_TBL   0x0112BDF8u
#define VA_OPT00_DESC_TBL  0x0112BE08u
#define VA_OPT06_Y_TABLE   0x0112C214u
#define VA_OPT06_BAR_TBL   0x0112C1F8u
#define VA_OPT06_LBL_TBL   0x0112C03Cu
#define VA_OPT06_DESC_TBL  0x0112C054u
#define VA_OPT06_FS_TBL    0x0112BFDCu
#define VA_OPT06_ONOFF_TBL 0x0112BF04u
#define VA_OPT06_FPS_TBL   0x0112C06Cu
#define VA_OPT06_QUAL_TBL  0x0112C074u
#define VA_OPT06_SPLIT_TBL 0x0112C07Cu
#define OPT06_TITLE_ID     0x08A6u
#define VA_STR_UP          0x00FA814Cu
#define VA_STR_DOWN        0x00FA8144u
#define VA_SCALE_SEL       0x00F554ECu
#define VA_SCALE_NORMAL    0x010062F8u

#define PAD_UP             0x10010u
#define PAD_DOWN           0x40040u

static int g_enabled = -1;
static int g_sub_mode = SUB_NONE;
static int g_opt00_sel;              /* slot selecionado no top20 (0..7) */
static int g_opt00_scroll;           /* rolagem do top20 (0..1) */
static int g_sub_sel;                /* slot selecionado em IA / Rede (0..6) */
static int g_sub_scroll;             /* rolagem em IA / Rede */
static int g_sys_sel;                /* slot selecionado em System Settings (0..6) */
static int g_sys_scroll;             /* rolagem em System Settings (0..total-7) */
static int g_suppress_opt00_labels;  /* suprime rótulos originais durante o passe base de top20 */
static int g_in_opt06_sys;
static int g_in_opt06_sys_draw;
static uint32_t g_opt06_cur_sel;
static uint32_t g_opt06_cur_scroll;
static uint32_t g_str_pool_va;
static uint32_t g_str_slot;

static int enabled(void)
{
    if (g_enabled < 0) {
        const char *e = getenv("RE5_MENU_EXT");
        g_enabled = !(e && !strcmp(e, "0"));
        RE5_INFO("menu_ext", "menus nativos estendidos (IA + Multiplayer LAN + System Settings Port): %s",
                 g_enabled ? "ligados" : "desligados (RE5_MENU_EXT=0)");
    }
    return g_enabled;
}

/* Quantas opções do port entram em System Settings. RE5_MENU_SYS_EXT=1|0 força. */
static int sys_ext_rows(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RE5_MENU_SYS_EXT");
#if defined(__ANDROID__)
        on = e && *e == '1';
#else
        on = !(e && *e == '0');
#endif
    }
    return on ? re5_sys_ext_count() : 0;
}

static uint32_t alloc_str_slot(void)
{
    if (!g_str_pool_va) {
        g_str_pool_va = re5_mem_alloc(0x2000u, RE5_PAGE_READWRITE, "menu_ext_str");
    }
    if (!g_str_pool_va) return 0u;
    uint32_t slot = (g_str_slot++) & 63u;
    return g_str_pool_va + slot * 128u;
}

static uint32_t write_guest_str(const char *s)
{
    uint32_t buf = alloc_str_slot();
    if (!buf) return 0u;
    size_t n = strlen(s);
    if (n > 115) n = 115;
    for (size_t i = 0; i < n; i++) wr8(buf + (uint32_t)i, (uint8_t)s[i]);
    wr8(buf + (uint32_t)n, 0);
    return buf;
}

static uint32_t guest_call(CPU *c, uint32_t va, uint32_t ecx, int argc, const uint32_t *argv)
{
    uint32_t saved_esp = c->esp;
    uint32_t saved_ecx = c->ecx;
    uint32_t saved_edx = c->edx;
    for (int i = argc - 1; i >= 0; i--) push32(c, argv[i]);
    push32(c, 0);
    c->ecx = ecx;
    re5_dispatch_host(c, va);   /* não dispatch direto: ver runtime.h */
    uint32_t ret = c->eax;
    c->esp = saved_esp;
    c->ecx = saved_ecx;
    c->edx = saved_edx;
    return ret;
}

static void draw_text(CPU *c, uint32_t self, const char *s, int x, int y, uint32_t color, uint32_t scale)
{
    uint32_t buf = write_guest_str(s);
    if (!buf) return;
    uint32_t colp = buf + 120u;
    wr32(colp, color);
    uint32_t args[5] = {buf, (uint32_t)x, (uint32_t)y, colp, scale};
    guest_call(c, VA_FN_STRING, self, 5, args);
}

static void draw_msg_label(CPU *c, uint32_t self, uint32_t msg_id, int x, int y, uint32_t color, uint32_t scale)
{
    uint32_t buf = alloc_str_slot();
    if (!buf) return;
    uint32_t colp = buf + 120u;
    wr32(colp, color);
    uint32_t args[5] = {msg_id, (uint32_t)x, (uint32_t)y, colp, scale};
    guest_call(c, VA_FN_MSG_LABEL, self, 5, args);
}

static uint32_t get_row_color_ex(CPU *c, uint32_t self, uint32_t sel, uint32_t disabled)
{
    uint32_t buf = alloc_str_slot();
    if (!buf) return 0xFFFFFFFFu;
    uint32_t colp = buf + 120u;
    wr32(colp, 0xFFFFFFFFu);
    uint32_t args[4] = {colp, sel, 0xFFu, disabled};
    guest_call(c, VA_FN_ROW_COLOR, self, 4, args);
    return rd32(colp);
}

static int is_mouse_owner(uint32_t self)
{
    uint32_t inp = rd32(VA_INPUT_OBJ);
    return inp && rd32(self + OFF_PLAYER) == rd32(inp + OFF_MOUSE_PLAYER);
}

static int confirm_triggered(CPU *c, uint32_t self, uint32_t pressed, uint32_t max_row)
{
    uint32_t inp = rd32(VA_INPUT_OBJ);
    if (inp && (pressed & rd32(inp + OFF_CONFIRM_MASK))) return 1;
    if (is_mouse_owner(self)) {
        uint32_t m = rd32(VA_MOUSE_OBJ);
        if (m) {
            uint32_t a[4] = {0u, max_row, 0u, 0u};
            if (guest_call(c, VA_FN_MOUSE_ROW, m, 4, a) & 0xFFu) return 1;
        }
    }
    return 0;
}

static int cancel_triggered(CPU *c, uint32_t self)
{
    return (guest_call(c, VA_FN_CANCEL_CHK, self, 0, NULL) & 0xFFu) != 0u;
}

static void gui_begin_frame(CPU *c, uint32_t self)
{
    guest_call(c, VA_FN_GUI_ANIM, self, 0, NULL);
    guest_call(c, VA_FN_GUI_TICK, self, 0, NULL);
    wr32(self + OFF_GUI_RST, 0u);
    uint32_t ga[2] = {rd32(self + OFF_GUI_ID), 0u};
    guest_call(c, VA_FN_GUI_BEGIN, self, 2, ga);
}

/* ============================================================================
 * 5. ENVOLTÓRIOS DO MENU RAIZ "OPÇÕES" (uIdOption00 / top20)
 * ============================================================================ */

RE5_LIFTED void re5_wrap_00A23090(CPU *c, re5_lifted_fn orig)
{
    if (enabled() && rd32(STACK_BASE(c) + c->esp + 4u) == 6u) {
        c->eax = 0;
        c->esp += 4u + 4u;   /* ret 4 */
        return;
    }
    orig(c);
}

RE5_LIFTED void re5_wrap_00A29C70(CPU *c, re5_lifted_fn orig)
{
    if (!enabled()) { orig(c); return; }
    uint32_t self = c->ecx;
    if (rd32(self + OFF_INGAME) != 0u) {
        g_sub_mode = SUB_NONE;
        orig(c);
        return;
    }

    uint32_t state = rd32(self + OFF_STATE) & 0xFFu;
    if (state == 0u) {
        /* Ao voltar de qualquer submenu, sincroniza o slot visual do top20. */
        if (g_sub_mode != SUB_NONE) {
            re5_net_ext_cancel_edit();
            g_sub_mode = SUB_NONE;
        }
        if (g_opt00_sel < 0 || g_opt00_sel >= OPT00_VISIBLE_ROWS) g_opt00_sel = 0;
        if (g_opt00_scroll < 0 || g_opt00_scroll > (OPT00_TOTAL_ITEMS - OPT00_VISIBLE_ROWS)) g_opt00_scroll = 0;
        wr32(self + OFF_SEL, (uint32_t)g_opt00_sel);
        orig(c);
        return;
    }

    if (state != 2u || rd32(self + OFF_CONFIRM) != 0u) {
        orig(c);
        return;
    }

    g_sub_mode = SUB_NONE;
    uint32_t pa[2] = {rd32(self + OFF_PAD), rd32(self + OFF_PLAYER)};
    uint32_t pressed = guest_call(c, VA_FN_PRESSED, self, 2, pa);
    uint32_t held    = guest_call(c, VA_FN_HELD, self, 2, pa);
    uint32_t sys = rd32(VA_SYS_OBJ);
    if (sys && rd8(sys + 0x10428u)) { pressed = 0u; held = 0u; }

    gui_begin_frame(c, self);

    uint32_t mu[3] = {0u, 0x8Cu, 0u};
    guest_call(c, VA_FN_MOUSE_UPD, self, 3, mu);

    /* ESC / Backspace / B / botão direito: sai de Opções para o Menu Principal. */
    if (cancel_triggered(c, self)) {
        guest_call(c, VA_FN_MOUSE_CLR, self, 0, NULL);
        guest_call(c, VA_FN_SND_CANCEL, self, 0, NULL);
        wr8(self + OFF_STATE, 3u);
        wr8(self + OFF_CLOSING, 1u);
        wr32(self + OFF_TIMER, 0u);
        guest_call(c, VA_FN_DRAW_OPT00, self, 0, NULL);
        c->esp += 4u;
        return;
    }

    /* Atalho nativo de Benchmark (botão Y/0x1000, tecla Z ou botão de canto 8). */
    {
        int bench = (pressed & 0x1000u) != 0u;
        uint32_t inp = rd32(VA_INPUT_OBJ);
        if (!bench && inp) {
            uint32_t ka[2] = {0x5Au, 0u};
            bench = (guest_call(c, VA_FN_KEY_DOWN, inp, 2, ka) & 0xFFu) != 0u;
        }
        if (!bench && is_mouse_owner(self)) {
            uint32_t m = rd32(VA_MOUSE_OBJ);
            if (m) {
                uint32_t ba[3] = {8u, 0u, 0u};
                bench = (guest_call(c, VA_FN_MOUSE_BTN, m, 3, ba) & 0xFFu) != 0u;
            }
        }
        if (bench) {
            guest_call(c, VA_FN_MOUSE_CLR, self, 0, NULL);
            guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
            wr32(self + OFF_BENCH_SEL, 0u);
            wr32(self + OFF_CONFIRM, 2u);
            wr8(self + OFF_STATE, 0x63u);
            guest_call(c, VA_FN_DRAW_OPT00, self, 0, NULL);
            c->esp += 4u;
            return;
        }
    }

    /* Confirmar item selecionado (0..8) */
    if (confirm_triggered(c, self, pressed, 7u)) {
        int item = g_opt00_scroll + g_opt00_sel;
        guest_call(c, VA_FN_MOUSE_CLR, self, 0, NULL);

        if (item == OPT00_ITEM_TWEAKS || item == OPT00_ITEM_AI || item == OPT00_ITEM_NET) {
            g_sub_mode = (item == OPT00_ITEM_TWEAKS) ? SUB_TWEAKS :
                         (item == OPT00_ITEM_AI)     ? SUB_AI     : SUB_NET;
            g_sub_sel = 0;
            g_sub_scroll = 0;
            if (g_sub_mode == SUB_NET) net_sync_from_runtime();
            /* Estado 6 de uIdOption00 (0x00A2A0D6) instancia uIdOption06 quando OFF_SEL == 5. */
            wr32(self + OFF_SEL, 5u);
            guest_call(c, VA_FN_SND_OPEN, self, 0, NULL);
            uint32_t oa[2] = {0x14u, 0x1Eu};
            guest_call(c, VA_FN_OPEN_SUB, self, 2, oa);
            wr8(self + OFF_STATE, 4u);
            guest_call(c, VA_FN_DRAW_OPT00, self, 0, NULL);
            c->esp += 4u;
            return;
        }

        if (item == OPT00_ITEM_DEFAULT) {
            wr32(self + OFF_SEL, 7u);
            wr32(self + OFF_CONFIRM, 1u);
            guest_call(c, VA_FN_SND_DENY, self, 0, NULL);
            wr8(self + OFF_STATE, 0x0Au);
            guest_call(c, VA_FN_DRAW_OPT00, self, 0, NULL);
            c->esp += 4u;
            return;
        }

        /* Submenus originais 0..5 (5 = System Settings com g_sub_mode == SUB_NONE). */
        uint32_t orig_row = (uint32_t)item;
        if (guest_call(c, VA_FN_ROW_DISABLED, self, 1, &orig_row) & 0xFFu) {
            guest_call(c, VA_FN_SND_DENY, self, 0, NULL);
        } else {
            if (item == OPT00_ITEM_SYS) {
                g_sys_loaded = 0; /* relê config.ini/re5_port.ini fresquinho */
                g_sys_sel = 0;
                g_sys_scroll = 0;
            }
            wr32(self + OFF_SEL, orig_row);
            guest_call(c, VA_FN_SND_OPEN, self, 0, NULL);
            wr8(self + OFF_STATE, 3u);
            wr8(self + OFF_FLASH, 1u);
            wr32(self + OFF_TIMER, rd32(VA_FLASH_DUR));
        }
        guest_call(c, VA_FN_DRAW_OPT00, self, 0, NULL);
        c->esp += 4u;
        return;
    }

    /* Roda do mouse (scroll 0..1 para os 9 itens nos 8 slots) */
    int max_scroll = OPT00_TOTAL_ITEMS - OPT00_VISIBLE_ROWS;
    if (is_mouse_owner(self)) {
        uint32_t m = rd32(VA_MOUSE_OBJ);
        if (m) {
            uint32_t wa[6] = {(uint32_t)g_opt00_scroll, 0u, (uint32_t)max_scroll, 0u, 1u, 2u};
            int ns = (int)guest_call(c, VA_FN_MOUSE_WHEEL, m, 6, wa);
            if (ns < 0) ns = 0;
            if (ns > max_scroll) ns = max_scroll;
            if (ns != g_opt00_scroll) {
                g_opt00_scroll = ns;
                guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
            }
        }
    }

    /* Hover do mouse nos 8 slots */
    {
        uint32_t ha[4] = {(uint32_t)g_opt00_sel, OPT00_VISIBLE_ROWS, 0u, 0u};
        int hovered = (int)guest_call(c, VA_FN_MOUSE_HOVER, self, 4, ha);
        if (hovered >= 0 && hovered < OPT00_VISIBLE_ROWS && hovered != g_opt00_sel) {
            g_opt00_sel = hovered;
            guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
        }
    }

    /* Setas Cima / Baixo com wrap-around nos 9 itens */
    int cur_item = g_opt00_scroll + g_opt00_sel;
    if (held & PAD_DOWN) {
        if (cur_item + 1 < OPT00_TOTAL_ITEMS) {
            if (g_opt00_sel + 1 < OPT00_VISIBLE_ROWS) g_opt00_sel++;
            else g_opt00_scroll++;
        } else {
            g_opt00_sel = 0;
            g_opt00_scroll = 0;
        }
        guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
    } else if (held & PAD_UP) {
        if (cur_item > 0) {
            if (g_opt00_sel > 0) g_opt00_sel--;
            else g_opt00_scroll--;
        } else {
            g_opt00_scroll = max_scroll;
            g_opt00_sel = OPT00_VISIBLE_ROWS - 1;
        }
        guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
    }

    wr32(self + OFF_SEL, (uint32_t)g_opt00_sel);
    guest_call(c, VA_FN_DRAW_OPT00, self, 0, NULL);
    c->esp += 4u;
}

RE5_LIFTED void re5_wrap_00A280C0(CPU *c, re5_lifted_fn orig)
{
    uint32_t self = c->ecx;
    if (!enabled() || rd32(self + OFF_INGAME) != 0u || rd32(self + OFF_CONFIRM) != 0u) {
        orig(c);
        return;
    }

    /* Roda o passe original com OFF_CONFIRM=3 para inicializar a tabela Y e desenhar o título
     * "OPTIONS" e as bordas, suprimindo os rótulos fixos de 8 linhas. */
    wr32(self + OFF_CONFIRM, 3u);
    g_suppress_opt00_labels = 1;
    orig(c);
    g_suppress_opt00_labels = 0;
    wr32(self + OFF_CONFIRM, 0u);

    for (int slot = 0; slot < OPT00_VISIBLE_ROWS; slot++) {
        int item = g_opt00_scroll + slot;
        int y = (int16_t)rd16(VA_OPT00_Y_TABLE + 2u * (uint32_t)slot);
        uint32_t bar_id = rd32(VA_OPT00_BAR_TBL + 4u * (uint32_t)slot);
        uint32_t sel = (slot == g_opt00_sel) ? 1u : 0u;
        uint32_t scale = rd32(sel ? VA_SCALE_SEL : VA_SCALE_NORMAL);

        if (item == OPT00_ITEM_TWEAKS || item == OPT00_ITEM_AI || item == OPT00_ITEM_NET) {
            uint32_t col = get_row_color_ex(c, self, sel, 0u);
            const char *lbl = (item == OPT00_ITEM_TWEAKS) ? "Ajustes do Port" :
                              (item == OPT00_ITEM_AI)     ? "IA Avancada"     : "Multiplayer LAN";
            draw_text(c, self, lbl, 0x280, y, col, scale);
            uint32_t rb[4] = {bar_id, OPT00_BAR_REF_ID, sel, (uint32_t)y};
            guest_call(c, VA_FN_RED_BAR, self, 4, rb);
        } else {
            uint32_t orig_row = (item == OPT00_ITEM_DEFAULT) ? 7u : (uint32_t)item;
            uint32_t dis = guest_call(c, VA_FN_ROW_DISABLED, self, 1, &orig_row) & 0xFFu;
            uint32_t col = get_row_color_ex(c, self, sel, dis);
            uint32_t lbl_id = rd16(VA_OPT00_LBL_TBL + 2u * orig_row);
            draw_msg_label(c, self, lbl_id, 0x280, y, col, scale);
            uint32_t rb[4] = {bar_id, lbl_id, sel, (uint32_t)y};
            guest_call(c, VA_FN_RED_BAR, self, 4, rb);
        }
    }

    int sel_item = g_opt00_scroll + g_opt00_sel;
    if (sel_item == OPT00_ITEM_TWEAKS) {
        draw_text(c, self, "Camera da Sheva, personalizacao da mira/laser e filtro de cor.",
                  0x280, DESC_Y, 0xFFFFFFFFu, F32_ONE);
    } else if (sel_item == OPT00_ITEM_AI) {
        draw_text(c, self, "Configura a IA da parceira e dos inimigos.", 0x280, DESC_Y, 0xFFFFFFFFu, F32_ONE);
    } else if (sel_item == OPT00_ITEM_NET) {
        draw_text(c, self, "Configura nome, bandeira, IP direto e status do multiplayer LAN.",
                  0x280, DESC_Y, 0xFFFFFFFFu, F32_ONE);
    } else {
        uint32_t orig_row = (sel_item == OPT00_ITEM_DEFAULT) ? 7u : (uint32_t)sel_item;
        uint32_t desc_id = rd16(VA_OPT00_DESC_TBL + 2u * orig_row);
        uint32_t da[2] = {desc_id, DESC_Y};
        guest_call(c, VA_FN_MSG_DESC, self, 2, da);
    }

    uint32_t bh[2] = {1u, 0xFFFFFFFFu};
    guest_call(c, VA_FN_BACK_HINT, self, 2, bh);
    c->ecx = self;
}

/* ============================================================================
 * 6. ENVOLTÓRIOS AUXILIARES DE uIdOption06 (ALOCAÇÃO, RÓTULOS E ROLAGEM 11+N)
 * ============================================================================ */

/* L_00A26FC0: fábrica de uIdOption06 — aloca 0x480 bytes zerados (em vez de 0x2D4)
 * para que índices >= 11 nunca leiam fora do bloco na heap do guest. */
RE5_LIFTED void re5_wrap_00A26FC0(CPU *c, re5_lifted_fn orig)
{
    if (!enabled()) { orig(c); return; }
    uint32_t mgr = rd32(VA_HEAP_MGR);
    if (!mgr) { orig(c); return; }
    uint32_t vt = rd32(mgr);
    uint32_t alloc_fn = vt ? rd32(vt + 0x14u) : 0u;
    if (!alloc_fn) { orig(c); return; }

    uint32_t aa[2] = {0x480u, 0x10u};
    uint32_t mem = guest_call(c, alloc_fn, mgr, 2, aa);
    if (!mem) {
        c->eax = 0;
        c->esp += 4u;
        return;
    }
    for (uint32_t off = 0; off < 0x480u; off += 4u) wr32(mem + off, 0u);
    uint32_t obj = guest_call(c, VA_FN_OPT06_CTOR, mem, 0, NULL);
    c->eax = obj;
    c->esp += 4u;
}

/* L_009E3660: navegação de cursor/scroll de uIdOption06, stdcall (6 args), ret 0x18. */
RE5_LIFTED void re5_wrap_009E3660(CPU *c, re5_lifted_fn orig)
{
    if (g_in_opt06_sys) {
        uint32_t sp = STACK_BASE(c) + c->esp;
        if (rd32(sp + 16u) == RE5_MX_ORIG_ITEMS && rd32(sp + 24u) == OPT06_VISIBLE_ROWS) {
            wr32(sp + 16u, (uint32_t)(RE5_MX_ORIG_ITEMS + sys_ext_rows()));
        }
    }
    orig(c);
}

/* L_007B59B0: roda do mouse, thiscall (6 args), ret 0x18. */
RE5_LIFTED void re5_wrap_007B59B0(CPU *c, re5_lifted_fn orig)
{
    if (g_in_opt06_sys) {
        uint32_t sp = STACK_BASE(c) + c->esp;
        uint32_t orig_max = RE5_MX_ORIG_ITEMS - OPT06_VISIBLE_ROWS; /* 4 */
        if (rd32(sp + 12u) == orig_max) {
            wr32(sp + 12u, orig_max + (uint32_t)sys_ext_rows());
        }
    }
    orig(c);
}

/* L_00A23980: "valor permitido?", thiscall (idx, val), ret 8. */
RE5_LIFTED void re5_wrap_00A23980(CPU *c, re5_lifted_fn orig)
{
    if (g_in_opt06_sys) {
        uint32_t idx = rd32(STACK_BASE(c) + c->esp + 4u);
        if (idx >= RE5_MX_ORIG_ITEMS) {
            c->eax = 0;
            c->esp += 4u + 8u;   /* ret 8 */
            return;
        }
    }
    orig(c);
}

/* L_00A17660: rótulo por ID de mensagem, thiscall (id, x, y, cor*, escala), ret 0x14. */
RE5_LIFTED void re5_wrap_00A17660(CPU *c, re5_lifted_fn orig)
{
    if (g_suppress_opt00_labels) {
        c->eax = 0;
        c->esp += 4u + 0x14u;
        return;
    }
    if (g_in_opt06_sys_draw) {
        uint32_t a = STACK_BASE(c) + c->esp;
        int x = (int)rd32(a + 8u);
        int y = (int)rd32(a + 12u);
        if (x == 0x17C) {
            for (uint32_t slot = 0; slot < OPT06_VISIBLE_ROWS; slot++) {
                int sy = (int16_t)rd16(VA_OPT06_Y_TABLE + 2u * slot);
                if (sy == y && (g_opt06_cur_scroll + slot) >= RE5_MX_ORIG_ITEMS) {
                    c->eax = 0;
                    c->esp += 4u + 0x14u;
                    return;
                }
            }
        }
    }
    orig(c);
}

/* L_00A17CF0: descrição por ID de mensagem, thiscall (id, y), ret 8. */
RE5_LIFTED void re5_wrap_00A17CF0(CPU *c, re5_lifted_fn orig)
{
    if (g_in_opt06_sys_draw) {
        int y = (int)rd32(STACK_BASE(c) + c->esp + 8u);
        if (y == DESC_Y && (g_opt06_cur_scroll + g_opt06_cur_sel) >= RE5_MX_ORIG_ITEMS) {
            c->eax = 0;
            c->esp += 4u + 8u;
            return;
        }
    }
    orig(c);
}

/* ============================================================================
 * 7. TELAS EM uIdOption06 / top30 (IA AVANCADA, MULTIPLAYER LAN, SYSTEM SETTINGS)
 * ============================================================================ */

static void update_dedicated_sub(CPU *c, uint32_t self, int mode)
{
    gui_begin_frame(c, self);

    uint32_t mu0[3] = {6u, 0x8Fu, 0u};
    uint32_t mu1[3] = {6u, 0x90u, 1u};
    uint32_t mu2[3] = {6u, 0u, 2u};
    guest_call(c, VA_FN_MOUSE_UPD, self, 3, mu0);
    guest_call(c, VA_FN_MOUSE_UPD, self, 3, mu1);
    guest_call(c, VA_FN_MOUSE_UPD, self, 3, mu2);

    /* Toca feedback sonoro pendente da edição inline de texto (Enter / ESC no SDL). */
    if (mode == SUB_NET && g_net_pending_sfx != 0) {
        guest_call(c, g_net_pending_sfx > 0 ? VA_FN_SND_VALUE : VA_FN_SND_CANCEL, self, 0, NULL);
        g_net_pending_sfx = 0;
    }

    uint32_t pa[2] = {rd32(self + OFF_PAD), rd32(self + OFF_PLAYER)};
    uint32_t pressed = guest_call(c, VA_FN_PRESSED, self, 2, pa);
    uint32_t held    = guest_call(c, VA_FN_HELD, self, 2, pa);
    uint32_t inp     = rd32(VA_INPUT_OBJ);
    uint32_t sys     = rd32(VA_SYS_OBJ);
    if (sys && rd8(sys + 0x10428u)) { pressed = 0u; held = 0u; }

    /* Durante digitação inline de Nome ou IP, Enter/A confirma o texto e ESC/B cancela a edição
     * (sem sair do painel MULTIPLAYER LAN). */
    if (mode == SUB_NET && re5_net_ext_is_editing()) {
        if (cancel_triggered(c, self)) {
            re5_net_ext_cancel_edit();
        } else if (inp && (pressed & rd32(inp + OFF_CONFIRM_MASK))) {
            net_commit_edit();
        } else if (is_mouse_owner(self)) {
            uint32_t m = rd32(VA_MOUSE_OBJ);
            if (m) {
                uint32_t a[4] = {0u, OPT06_VISIBLE_ROWS - 1, 0u, 0u};
                uint32_t b8[3] = {8u, 0u, 0u};
                if ((guest_call(c, VA_FN_MOUSE_ROW, m, 4, a) & 0xFFu) ||
                    (guest_call(c, VA_FN_MOUSE_BTN, m, 3, b8) & 0xFFu)) {
                    net_commit_edit();
                }
            }
        }
        if (g_net_pending_sfx != 0) {
            guest_call(c, g_net_pending_sfx > 0 ? VA_FN_SND_VALUE : VA_FN_SND_CANCEL, self, 0, NULL);
            g_net_pending_sfx = 0;
        }
        wr32(self + OFF_SEL, (uint32_t)g_sub_sel);
        wr32(self + OFF_SCROLL, (uint32_t)g_sub_scroll);
        guest_call(c, VA_FN_DRAW_OPT06, self, 0, NULL);
        c->esp += 4u;
        return;
    }

    if (g_net_edit_cooldown > 0) {
        g_net_edit_cooldown--;
        pressed = 0u;
    } else if (cancel_triggered(c, self)) {
        guest_call(c, VA_FN_MOUSE_CLR, self, 0, NULL);
        guest_call(c, VA_FN_SND_CANCEL, self, 0, NULL);
        wr8(self + OFF_CLOSING, 1u);
        wr32(self + OFF_TIMER, 0u);
        wr8(self + OFF_STATE, 0x5Au);
        guest_call(c, VA_FN_DRAW_OPT06, self, 0, NULL);
        c->esp += 4u;
        return;
    }

    /* Enter no teclado, botão A no controle ou clique no botão Confirm do rodapé (8):
     * salva a configuração do painel (re5_port.ini) e volta para o menu Opções. */
    {
        int save_and_close = (inp && (pressed & rd32(inp + OFF_CONFIRM_MASK))) != 0;
        if (!save_and_close && is_mouse_owner(self)) {
            uint32_t m = rd32(VA_MOUSE_OBJ);
            if (m) {
                uint32_t b8[3] = {8u, 0u, 0u};
                if (guest_call(c, VA_FN_MOUSE_BTN, m, 3, b8) & 0xFFu) save_and_close = 1;
            }
        }
        if (save_and_close) {
            re5_port_save(NULL);
            guest_call(c, VA_FN_MOUSE_CLR, self, 0, NULL);
            guest_call(c, VA_FN_SND_OPEN, self, 0, NULL);
            wr8(self + OFF_CLOSING, 1u);
            wr32(self + OFF_TIMER, 0u);
            wr8(self + OFF_STATE, 0x5Au);
            guest_call(c, VA_FN_DRAW_OPT06, self, 0, NULL);
            c->esp += 4u;
            return;
        }
    }

    int nopts = (mode == SUB_AI)     ? re5_menu_ext_count() :
                (mode == SUB_TWEAKS) ? re5_tweaks_ext_count() : re5_net_ext_count();
    int max_scroll = nopts > OPT06_VISIBLE_ROWS ? nopts - OPT06_VISIBLE_ROWS : 0;
    int vis = nopts < OPT06_VISIBLE_ROWS ? nopts : OPT06_VISIBLE_ROWS;

    if (is_mouse_owner(self) && max_scroll > 0) {
        uint32_t m = rd32(VA_MOUSE_OBJ);
        if (m) {
            uint32_t wa[6] = {(uint32_t)g_sub_scroll, 0u, (uint32_t)max_scroll, 0u, 1u, 2u};
            int ns = (int)guest_call(c, VA_FN_MOUSE_WHEEL, m, 6, wa);
            if (ns < 0) ns = 0;
            if (ns > max_scroll) ns = max_scroll;
            if (ns != g_sub_scroll) {
                g_sub_scroll = ns;
                guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
            }
        }
    }

    {
        uint32_t ha[4] = {(uint32_t)g_sub_sel, (uint32_t)vis, 0u, 0u};
        int hovered = (int)guest_call(c, VA_FN_MOUSE_HOVER, self, 4, ha);
        if (hovered >= 0 && hovered < vis && hovered != g_sub_sel) {
            g_sub_sel = hovered;
            guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
        }
    }

    int idx = g_sub_scroll + g_sub_sel;
    if (held & PAD_DOWN) {
        if (idx + 1 < nopts) {
            if (g_sub_sel + 1 < vis) g_sub_sel++;
            else g_sub_scroll++;
            guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
        }
    } else if (held & PAD_UP) {
        if (idx > 0) {
            if (g_sub_sel > 0) g_sub_sel--;
            else g_sub_scroll--;
            guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
        }
    } else {
        int dir = (held & RE5_MX_PAD_RIGHT) ? 1 : (held & RE5_MX_PAD_LEFT) ? -1 : 0;
        if (!dir && is_mouse_owner(self)) {
            uint32_t m = rd32(VA_MOUSE_OBJ);
            if (m) {
                uint32_t ar[3] = {1u, 0u, 1u};
                uint32_t al[3] = {0u, 0u, 1u};
                if (guest_call(c, VA_FN_MOUSE_BTN, m, 3, ar) & 0xFFu) dir = 1;
                else if (guest_call(c, VA_FN_MOUSE_BTN, m, 3, al) & 0xFFu) dir = -1;
            }
        }
        if (dir) {
            int changed = (mode == SUB_AI)     ? re5_menu_ext_adjust(idx, dir) :
                          (mode == SUB_TWEAKS) ? re5_tweaks_ext_adjust(idx, dir) :
                                                 re5_net_ext_adjust(idx, dir);
            if (changed) guest_call(c, VA_FN_SND_VALUE, self, 0, NULL);
        } else if (mode == SUB_NET && (idx == RE5_NET_OPT_NAME || idx == RE5_NET_OPT_HOSTS)) {
            /* Nos campos de texto (Nome / IP), clique direto na linha ou Espaço/F2 abre digitação inline. */
            int open_edit = 0;
            if (inp) {
                uint32_t ks[2] = {0x20u, 0u}; /* VK_SPACE */
                uint32_t kf[2] = {0x71u, 0u}; /* VK_F2 */
                if ((guest_call(c, VA_FN_KEY_DOWN, inp, 2, ks) & 0xFFu) ||
                    (guest_call(c, VA_FN_KEY_DOWN, inp, 2, kf) & 0xFFu))
                    open_edit = 1;
            }
            if (!open_edit && is_mouse_owner(self)) {
                uint32_t m = rd32(VA_MOUSE_OBJ);
                if (m) {
                    uint32_t rc[4] = {0u, (uint32_t)(vis - 1), 0u, 0u};
                    if (guest_call(c, VA_FN_MOUSE_ROW, m, 4, rc) & 0xFFu) open_edit = 1;
                }
            }
            if (open_edit && re5_net_ext_activate(idx))
                guest_call(c, VA_FN_SND_VALUE, self, 0, NULL);
        }
    }

    wr32(self + OFF_SEL, (uint32_t)g_sub_sel);
    wr32(self + OFF_SCROLL, (uint32_t)g_sub_scroll);
    guest_call(c, VA_FN_DRAW_OPT06, self, 0, NULL);
    c->esp += 4u;
}

/* Linhas de System Settings. Sem as opções do port (padrão no Android, até depois da 0.2.2): só as do jogo. Com elas:
 * Renderizador no topo, as do jogo, e as demais do port. No Android a linha FullScreen do jogo nunca aparece: ele é
 * sempre tela inteira (re5/android_sysmenu.h). */
#if defined(__ANDROID__)
#define SYS_ORIG_ROWS RE5_SYSMENU_ITEMS
#define SYS_ORIG_ITEM(row) re5_sysmenu_item(row)
/* O valor de FullScreen volta para a cópia que a tela guardou ao abrir (pausa e "Padrão" ainda passam por ele). */
static void keep_fullscreen(uint32_t self) { wr32(self + 0x194u, rd32(self + 0x1ECu)); }
#else
#define SYS_ORIG_ROWS RE5_MX_ORIG_ITEMS
#define SYS_ORIG_ITEM(row) (row)
static void keep_fullscreen(uint32_t self) { (void)self; }
#endif

static int sys_total_items(void) { return SYS_ORIG_ROWS + sys_ext_rows(); }

static int sys_visual_to_port(int v)
{
    if (!sys_ext_rows()) return -1;
    if (v == 0) return RE5_SYS_OPT_RENDERER;
    if (v >= 1 + SYS_ORIG_ROWS) return v - SYS_ORIG_ROWS;
    return -1;
}

static int sys_visual_to_orig(int v)
{
    int row = v - (sys_ext_rows() ? 1 : 0);
    return row >= 0 && row < SYS_ORIG_ROWS ? SYS_ORIG_ITEM(row) : -1;
}

static uint32_t orig_item_arrows(CPU *c, uint32_t self, int orig_i)
{
    int val = (int)rd32(self + 0x190u + 4u * (uint32_t)orig_i);
    int cnt = (int)rd32(self + 0x1BCu + 4u * (uint32_t)orig_i);
    uint32_t mask = 0u;
    for (int v = val - 1; v >= 0; v--) {
        uint32_t a[2] = {(uint32_t)orig_i, (uint32_t)v};
        if (guest_call(c, VA_FN_IS_VAL_OK, self, 2, a)) { mask |= 1u; break; }
    }
    for (int v = val + 1; v < cnt; v++) {
        uint32_t a[2] = {(uint32_t)orig_i, (uint32_t)v};
        if (guest_call(c, VA_FN_IS_VAL_OK, self, 2, a)) { mask |= 2u; break; }
    }
    return mask;
}

static int orig_item_adjust(CPU *c, uint32_t self, int orig_i, int dir)
{
    int val = (int)rd32(self + 0x190u + 4u * (uint32_t)orig_i);
    int cnt = (int)rd32(self + 0x1BCu + 4u * (uint32_t)orig_i);
    for (int v = val + dir; v >= 0 && v < cnt; v += dir) {
        uint32_t a[2] = {(uint32_t)orig_i, (uint32_t)v};
        if (guest_call(c, VA_FN_IS_VAL_OK, self, 2, a)) {
            wr32(self + 0x190u + 4u * (uint32_t)orig_i, (uint32_t)v);
            return 1;
        }
    }
    return 0;
}

static uint32_t draw_orig_sys_row(CPU *c, uint32_t self, int orig_i, int y, uint32_t col, uint32_t scale)
{
    uint32_t lbl_id = rd16(VA_OPT06_LBL_TBL + 2u * (uint32_t)orig_i);
    draw_msg_label(c, self, lbl_id, 0x17C, y, col, scale);

    uint32_t val = rd32(self + 0x190u + 4u * (uint32_t)orig_i);
    uint32_t cnt = rd32(self + 0x1BCu + 4u * (uint32_t)orig_i);
    uint32_t sys = rd32(VA_SYS_OBJ);

    switch (orig_i) {
    case 0: /* Resolution */
        if (val < cnt && sys) {
            uint32_t a[2] = {0u, val};
            uint32_t sp = guest_call(c, VA_FN_GET_OPT_STR, sys, 2, a);
            if (sp) {
                char buf[48];
                size_t k = 0;
                for (; k + 1 < sizeof buf; k++) {
                    uint8_t ch = rd8(sp + (uint32_t)k);
                    if (!ch) break;
                    buf[k] = (char)ch;
                }
                buf[k] = 0;
                draw_text(c, self, buf, 0x33E, y, col, scale);
            }
            return rd16(VA_OPT06_LBL_TBL);
        }
        draw_msg_label(c, self, 0x08C4u, 0x33E, y, col, scale);
        return 0x08C4u;
    case 1: /* FullScreen */
        draw_msg_label(c, self, rd16(VA_OPT06_FS_TBL + 2u * val), 0x33E, y, col, scale);
        return rd16(VA_OPT06_FS_TBL + 2u * val);
    case 2: /* RefreshRate */
        if (sys) {
            uint32_t a[2] = {2u, val};
            uint32_t sp = guest_call(c, VA_FN_GET_OPT_STR, sys, 2, a);
            if (sp) {
                char buf[48];
                size_t k = 0;
                for (; k + 4 < sizeof buf; k++) {
                    uint8_t ch = rd8(sp + (uint32_t)k);
                    if (!ch) break;
                    buf[k] = (char)ch;
                }
                buf[k] = 'H'; buf[k + 1] = 'z'; buf[k + 2] = 0;
                draw_text(c, self, buf, 0x33E, y, col, scale);
            }
        }
        return OPT06_BAR_REF_ID;
    case 3: /* VSYNC */
    case 6: /* MotionBlurQuality */
        draw_msg_label(c, self, rd16(VA_OPT06_ONOFF_TBL + 2u * val), 0x33E, y, col, scale);
        return rd16(VA_OPT06_ONOFF_TBL + 2u * val);
    case 4: /* FrameRate */
        draw_msg_label(c, self, rd16(VA_OPT06_FPS_TBL + 2u * val), 0x33E, y, col, scale);
        return rd16(VA_OPT06_FPS_TBL + 2u * val);
    case 5: /* MSAA */
        if (val == 0u) {
            draw_msg_label(c, self, 0x08B0u, 0x33E, y, col, scale);
            return 0x08B0u;
        }
        if (sys) {
            uint32_t a[2] = {5u, val};
            uint32_t sp = guest_call(c, VA_FN_GET_OPT_STR, sys, 2, a);
            if (sp) {
                char buf[48];
                size_t k = 0;
                for (; k + 1 < sizeof buf; k++) {
                    uint8_t ch = rd8(sp + (uint32_t)k);
                    if (!ch) break;
                    buf[k] = (char)ch;
                }
                buf[k] = 0;
                draw_text(c, self, buf, 0x33E, y, col, scale);
            }
        }
        return OPT06_BAR_REF_ID;
    case 7: /* ShadowQuality */
    case 8: /* TextureDetail */
    case 9: /* ScreenQuality */
        draw_msg_label(c, self, rd16(VA_OPT06_QUAL_TBL + 2u * val), 0x33E, y, col, scale);
        return rd16(VA_OPT06_QUAL_TBL + 2u * val);
    case 10: /* SplitModeQuality */
        draw_msg_label(c, self, rd16(VA_OPT06_SPLIT_TBL + 2u * val), 0x33E, y, col, scale);
        return rd16(VA_OPT06_SPLIT_TBL + 2u * val);
    default:
        return OPT06_BAR_REF_ID;
    }
}

RE5_LIFTED void re5_wrap_00A2BD00(CPU *c, re5_lifted_fn orig)
{
    if (!enabled()) { orig(c); return; }
    uint32_t self = c->ecx;
    uint32_t state = rd32(self + OFF_STATE) & 0xFFu;

    /* Caso 1: Telas dedicadas AJUSTES DO PORT, IA AVANCADA ou MULTIPLAYER LAN */
    if (g_sub_mode == SUB_TWEAKS || g_sub_mode == SUB_AI || g_sub_mode == SUB_NET) {
        if (state != 3u) { orig(c); return; }
        update_dedicated_sub(c, self, g_sub_mode);
        return;
    }

    /* Caso 2: System Settings (Renderizador no topo + 11 originais + Gráficos/CPU do Port) */
    if (state != 3u || rd32(self + OFF_INGAME) != 0u || rd32(self + OFF_OPT06_MODE) != 0u) {
        orig(c);
        if (state == 3u) keep_fullscreen(self);
        return;
    }

    /* Se Cancelar (ESC/Botão Direito), Confirmar (Enter/Botão 8) ou Default (Z/Botão 7)
     * forem acionados, delega direto à máquina original para Reset/Confirmação/config.ini. */
    uint32_t pa[2] = {rd32(self + OFF_PAD), rd32(self + OFF_PLAYER)};
    uint32_t pressed = guest_call(c, VA_FN_PRESSED, self, 2, pa);
    uint32_t held    = guest_call(c, VA_FN_HELD, self, 2, pa);
    uint32_t sys     = rd32(VA_SYS_OBJ);
    if (sys && rd8(sys + 0x10428u)) { pressed = 0u; held = 0u; }

    {
        int delegate = cancel_triggered(c, self);
        uint32_t inp = rd32(VA_INPUT_OBJ);
        if (!delegate && inp && (pressed & rd32(inp + OFF_CONFIRM_MASK))) delegate = 1;
        if (!delegate && (pressed & 0x8000u)) delegate = 1;
        if (!delegate && inp) {
            uint32_t ka[2] = {0x5Au, 0u};
            if (guest_call(c, VA_FN_KEY_DOWN, inp, 2, ka) & 0xFFu) delegate = 1;
        }
        if (!delegate && is_mouse_owner(self)) {
            uint32_t m = rd32(VA_MOUSE_OBJ);
            if (m) {
                uint32_t b8[3] = {8u, 0u, 0u};
                uint32_t b7[3] = {7u, 0u, 0u};
                if ((guest_call(c, VA_FN_MOUSE_BTN, m, 3, b8) & 0xFFu) ||
                    (guest_call(c, VA_FN_MOUSE_BTN, m, 3, b7) & 0xFFu))
                    delegate = 1;
            }
        }
        if (delegate) {
            keep_fullscreen(self);
            wr32(self + OFF_SEL, 0u);
            wr32(self + OFF_SCROLL, 0u);
            c->ecx = self;
            orig(c);
            return;
        }
    }

    gui_begin_frame(c, self);

    uint32_t mu0[3] = {6u, 0x8Fu, 0u};
    uint32_t mu1[3] = {6u, 0x90u, 1u};
    uint32_t mu2[3] = {6u, 0u, 2u};
    guest_call(c, VA_FN_MOUSE_UPD, self, 3, mu0);
    guest_call(c, VA_FN_MOUSE_UPD, self, 3, mu1);
    guest_call(c, VA_FN_MOUSE_UPD, self, 3, mu2);

    int total = sys_total_items();
    int max_scroll = total > OPT06_VISIBLE_ROWS ? total - OPT06_VISIBLE_ROWS : 0;

    /* Roda do mouse */
    if (is_mouse_owner(self) && max_scroll > 0) {
        uint32_t m = rd32(VA_MOUSE_OBJ);
        if (m) {
            uint32_t wa[6] = {(uint32_t)g_sys_scroll, 0u, (uint32_t)max_scroll, 0u, 1u, 2u};
            int ns = (int)guest_call(c, VA_FN_MOUSE_WHEEL, m, 6, wa);
            if (ns < 0) ns = 0;
            if (ns > max_scroll) ns = max_scroll;
            if (ns != g_sys_scroll) {
                g_sys_scroll = ns;
                guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
            }
        }
    }

    /* Hover do mouse nas 7 linhas visíveis */
    {
        uint32_t ha[4] = {(uint32_t)g_sys_sel, OPT06_VISIBLE_ROWS, 0u, 0u};
        int hovered = (int)guest_call(c, VA_FN_MOUSE_HOVER, self, 4, ha);
        if (hovered >= 0 && hovered < OPT06_VISIBLE_ROWS && hovered != g_sys_sel) {
            g_sys_sel = hovered;
            guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
        }
    }

    int v = g_sys_scroll + g_sys_sel;
    if (held & PAD_DOWN) {
        if (v + 1 < total) {
            if (g_sys_sel + 1 < OPT06_VISIBLE_ROWS) g_sys_sel++;
            else g_sys_scroll++;
        } else {
            g_sys_sel = 0;
            g_sys_scroll = 0;
        }
        guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
    } else if (held & PAD_UP) {
        if (v > 0) {
            if (g_sys_sel > 0) g_sys_sel--;
            else g_sys_scroll--;
        } else {
            g_sys_scroll = max_scroll;
            g_sys_sel = OPT06_VISIBLE_ROWS - 1;
        }
        guest_call(c, VA_FN_SND_MOVE, self, 0, NULL);
    } else {
        int dir = (held & RE5_MX_PAD_RIGHT) ? 1 : (held & RE5_MX_PAD_LEFT) ? -1 : 0;
        if (!dir && is_mouse_owner(self)) {
            uint32_t m = rd32(VA_MOUSE_OBJ);
            if (m) {
                uint32_t ar[3] = {1u, 0u, 1u};
                uint32_t al[3] = {0u, 0u, 1u};
                if (guest_call(c, VA_FN_MOUSE_BTN, m, 3, ar) & 0xFFu) dir = 1;
                else if (guest_call(c, VA_FN_MOUSE_BTN, m, 3, al) & 0xFFu) dir = -1;
                else if (sys_visual_to_port(v) == RE5_SYS_OPT_CACHE_CLEAR) {
                    uint32_t rc[4] = {0u, OPT06_VISIBLE_ROWS - 1, 0u, 0u};
                    if (guest_call(c, VA_FN_MOUSE_ROW, m, 4, rc) & 0xFFu) dir = 1;
                }
            }
        }
        if (dir) {
            int port_row = sys_visual_to_port(v);
            int orig_i = sys_visual_to_orig(v);
            if (port_row >= 0) {
                if (re5_sys_ext_adjust(port_row, dir)) {
                    if (port_row == RE5_SYS_OPT_CPU_THREADS && sys) {
                        wr32(sys + OFF_JOBTHREAD, (uint32_t)(re5_sys_ext_get(port_row) + 1));
                    }
                    guest_call(c, VA_FN_SND_VALUE, self, 0, NULL);
                }
            } else if (orig_i >= 0) {
                if (orig_item_adjust(c, self, orig_i, dir)) {
                    guest_call(c, VA_FN_SND_VALUE, self, 0, NULL);
                }
            }
        }
    }

    wr32(self + OFF_SEL, (uint32_t)g_sys_sel);
    wr32(self + OFF_SCROLL, (uint32_t)g_sys_scroll);
    guest_call(c, VA_FN_DRAW_OPT06, self, 0, NULL);
    c->esp += 4u;
}

static void draw_dedicated_sub(CPU *c, uint32_t self, int mode)
{
    uint32_t sys = rd32(VA_SYS_OBJ);
    if (sys && rd8(sys + 0x10528u)) { c->esp += 4u; return; }

    uint32_t fa[3] = {0u, 0xFFu, 0u};
    uint32_t alpha = guest_call(c, VA_FN_FADE_ALPHA, self, 3, fa) & 0xFFu;

    uint32_t ta[1] = {0xFFFFFFFFu};
    guest_call(c, VA_FN_TITLE, self, 1, ta);
    const char *title = (mode == SUB_TWEAKS) ? "AJUSTES DO PORT" :
                        (mode == SUB_AI)     ? "IA AVANCADA"     : "MULTIPLAYER LAN";
    draw_text(c, self, title, 0x280, TITLE_Y, (alpha << 24) | 0x00FFFFFFu, F32_TITLE_SCALE);

    int nopts = (mode == SUB_AI)     ? re5_menu_ext_count() :
                (mode == SUB_TWEAKS) ? re5_tweaks_ext_count() : re5_net_ext_count();
    int max_scroll = nopts > OPT06_VISIBLE_ROWS ? nopts - OPT06_VISIBLE_ROWS : 0;

    for (int slot = 0; slot < OPT06_VISIBLE_ROWS; slot++) {
        int i = g_sub_scroll + slot;
        int y = (int16_t)rd16(VA_OPT06_Y_TABLE + 2u * (uint32_t)slot);
        uint32_t bar_id = rd32(VA_OPT06_BAR_TBL + 4u * (uint32_t)slot);
        uint32_t sel = (slot == g_sub_sel) ? 1u : 0u;
        uint32_t col = get_row_color_ex(c, self, sel, 0u);
        uint32_t scale = rd32(sel ? VA_SCALE_SEL : VA_SCALE_NORMAL);

        if (i < nopts) {
            if (mode == SUB_AI) {
                const re5_mx_option *o = re5_menu_ext_option(i);
                draw_text(c, self, o->label, 0x17C, y, col, scale);
                draw_text(c, self, o->values[re5_menu_ext_get(i)], 0x33E, y, col, scale);
            } else if (mode == SUB_TWEAKS) {
                const re5_mx_option *o = re5_tweaks_ext_option(i);
                draw_text(c, self, o->label, 0x17C, y, col, scale);
                draw_text(c, self, o->values[re5_tweaks_ext_get(i)], 0x33E, y, col, scale);
            } else {
                char valbuf[64];
                re5_net_ext_value(i, valbuf, sizeof valbuf);
                draw_text(c, self, re5_net_ext_label(i), 0x17C, y, col, scale);
                draw_text(c, self, valbuf, 0x33E, y, col, scale);
            }
        }

        char bar_name[16];
        snprintf(bar_name, sizeof bar_name, "bar_%02u", bar_id);
        uint32_t bbuf = write_guest_str(bar_name);
        if (bbuf) {
            uint32_t da[2] = {bbuf, alpha};
            guest_call(c, VA_FN_BAR_DIV, self, 2, da);
        }

        uint32_t rb[4] = {bar_id, OPT06_BAR_REF_ID, sel, 0xFFFFFFFFu};
        guest_call(c, VA_FN_RED_BAR, self, 4, rb);
    }

    uint32_t rz[1] = {0u};
    if (guest_call(c, VA_FN_FADE_READY, self, 1, rz) & 0xFFu) {
        int idx = g_sub_scroll + g_sub_sel;
        uint32_t sel_bar = rd32(VA_OPT06_BAR_TBL + 4u * (uint32_t)g_sub_sel);
        uint32_t arrows = (mode == SUB_AI)     ? re5_menu_ext_arrows(idx) :
                          (mode == SUB_TWEAKS) ? re5_tweaks_ext_arrows(idx) : re5_net_ext_arrows(idx);
        uint32_t aa[2] = {sel_bar, arrows};
        guest_call(c, VA_FN_RED_ARROWS, self, 2, aa);

        if (idx >= 0 && idx < nopts) {
            if (mode == SUB_AI) {
                const re5_mx_option *o = re5_menu_ext_option(idx);
                draw_text(c, self, o->desc, 0x280, DESC_Y, 0xFFFFFFFFu, F32_ONE);
            } else if (mode == SUB_TWEAKS) {
                const re5_mx_option *o = re5_tweaks_ext_option(idx);
                draw_text(c, self, o->desc, 0x280, DESC_Y, 0xFFFFFFFFu, F32_ONE);
            } else {
                char descbuf[128];
                re5_net_ext_desc(idx, descbuf, sizeof descbuf);
                draw_text(c, self, descbuf, 0x280, DESC_Y, 0xFFFFFFFFu, F32_ONE);
            }
        }

        if (g_sub_scroll > 0) {
            uint32_t ua[1] = {VA_STR_UP};
            guest_call(c, VA_FN_SCROLL_ARR, self, 1, ua);
        }
        if (g_sub_scroll < max_scroll) {
            uint32_t da[1] = {VA_STR_DOWN};
            guest_call(c, VA_FN_SCROLL_ARR, self, 1, da);
        }

        /* Rodapé nativo: mostra "[Enter/A] Confirm" + "[Esc/B] Back" (0x10), ou apenas Back durante digitação. */
        uint32_t bh[2] = {(mode == SUB_NET && re5_net_ext_is_editing()) ? 1u : 0x10u, 0xFFFFFFFFu};
        guest_call(c, VA_FN_BACK_HINT, self, 2, bh);
    }

    c->esp += 4u;
}

RE5_LIFTED void re5_wrap_00A296C0(CPU *c, re5_lifted_fn orig)
{
    if (!enabled()) { orig(c); return; }
    uint32_t self = c->ecx;

    if (g_sub_mode == SUB_TWEAKS || g_sub_mode == SUB_AI || g_sub_mode == SUB_NET) {
        draw_dedicated_sub(c, self, g_sub_mode);
        return;
    }

    /* Pausa in-game ou diálogo de confirmação de 15s (+0x2C4 != 0): mantém desenho 100% original. */
    if (rd32(self + OFF_INGAME) != 0u || rd32(self + OFF_OPT06_MODE) != 0u) {
        orig(c);
        return;
    }

    uint32_t sys = rd32(VA_SYS_OBJ);
    if (sys && rd8(sys + 0x10528u)) { c->esp += 4u; return; }

    uint32_t fa[3] = {0u, 0xFFu, 0u};
    uint32_t alpha = guest_call(c, VA_FN_FADE_ALPHA, self, 3, fa) & 0xFFu;

    /* Título nativo "SYSTEM SETTINGS" + bordas do top30 */
    uint32_t ta[1] = {OPT06_TITLE_ID};
    guest_call(c, VA_FN_TITLE, self, 1, ta);

    int total = sys_total_items();
    int max_scroll = total > OPT06_VISIBLE_ROWS ? total - OPT06_VISIBLE_ROWS : 0;

    for (int slot = 0; slot < OPT06_VISIBLE_ROWS; slot++) {
        int v = g_sys_scroll + slot;
        int y = (int16_t)rd16(VA_OPT06_Y_TABLE + 2u * (uint32_t)slot);
        uint32_t bar_id = rd32(VA_OPT06_BAR_TBL + 4u * (uint32_t)slot);
        uint32_t sel = (slot == g_sys_sel) ? 1u : 0u;
        uint32_t col = get_row_color_ex(c, self, sel, 0u);
        uint32_t scale = rd32(sel ? VA_SCALE_SEL : VA_SCALE_NORMAL);
        uint32_t bar_ref = OPT06_BAR_REF_ID;

        int port_row = sys_visual_to_port(v);
        int orig_i = sys_visual_to_orig(v);
        if (port_row >= 0) {
            const re5_mx_option *o = re5_sys_ext_option(port_row);
            draw_text(c, self, o->label, 0x17C, y, col, scale);
            draw_text(c, self, o->values[re5_sys_ext_get(port_row)], 0x33E, y, col, scale);
        } else if (orig_i >= 0) {
            bar_ref = draw_orig_sys_row(c, self, orig_i, y, col, scale);
        }

        char bar_name[16];
        snprintf(bar_name, sizeof bar_name, "bar_%02u", bar_id);
        uint32_t bbuf = write_guest_str(bar_name);
        if (bbuf) {
            uint32_t da[2] = {bbuf, alpha};
            guest_call(c, VA_FN_BAR_DIV, self, 2, da);
        }

        uint32_t rb[4] = {bar_id, bar_ref, sel, 0xFFFFFFFFu};
        guest_call(c, VA_FN_RED_BAR, self, 4, rb);
    }

    uint32_t rz[1] = {0u};
    if (guest_call(c, VA_FN_FADE_READY, self, 1, rz) & 0xFFu) {
        int v = g_sys_scroll + g_sys_sel;
        uint32_t sel_bar = rd32(VA_OPT06_BAR_TBL + 4u * (uint32_t)g_sys_sel);
        int port_row = sys_visual_to_port(v);
        int orig_i = sys_visual_to_orig(v);

        if (port_row >= 0) {
            const re5_mx_option *o = re5_sys_ext_option(port_row);
            uint32_t aa[2] = {sel_bar, re5_sys_ext_arrows(port_row)};
            guest_call(c, VA_FN_RED_ARROWS, self, 2, aa);
            draw_text(c, self, o->desc, 0x280, DESC_Y, 0xFFFFFFFFu, F32_ONE);
        } else if (orig_i >= 0) {
            uint32_t aa[2] = {sel_bar, orig_item_arrows(c, self, orig_i)};
            guest_call(c, VA_FN_RED_ARROWS, self, 2, aa);
            uint32_t desc_id = rd16(VA_OPT06_DESC_TBL + 2u * (uint32_t)orig_i);
            uint32_t da[2] = {desc_id, DESC_Y};
            guest_call(c, VA_FN_MSG_DESC, self, 2, da);
        }

        if (g_sys_scroll > 0) {
            uint32_t ua[1] = {VA_STR_UP};
            guest_call(c, VA_FN_SCROLL_ARR, self, 1, ua);
        }
        if (g_sys_scroll < max_scroll) {
            uint32_t da[1] = {VA_STR_DOWN};
            guest_call(c, VA_FN_SCROLL_ARR, self, 1, da);
        }

        /* Dicas nativas de rodapé do System Settings (Confirm / Default / Back) */
        uint32_t inp = rd32(VA_INPUT_OBJ);
        uint32_t neg = 0xFFFFFFFFu;
        int is_pad = inp ? (guest_call(c, VA_FN_IS_PAD, inp, 1, &neg) & 0xFFu) : 0;
        uint32_t h1[2] = {0x10u, 0xFFFFFFFFu};
        uint32_t h2[2] = {is_pad ? 0u : 0x0Eu, 0xFFFFFFFFu};
        guest_call(c, VA_FN_BACK_HINT, self, 2, h1);
        guest_call(c, VA_FN_BACK_HINT, self, 2, h2);
    }

    c->esp += 4u;
}
