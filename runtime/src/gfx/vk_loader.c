/*
 * vk_loader.c - carregador compartilhado entre vk2 e DXVK no Android.
 *
 * Driver Vulkan customizado (Turnip/Qualcomm em pacote AdrenoTools): o app Java passa as variáveis
 * RE5VK_* (GameActivity.applyVulkanDriverEnv) e este arquivo abre o libvulkan pelo libadrenotools.
 * Como o gancho do adrenotools cai em silêncio no driver do sistema quando não consegue abrir o
 * customizado, o carregamento só conta como "em uso" depois de uma instância de teste e da conferência
 * do /proc/self/maps; qualquer falha volta ao driver do sistema e fica no arquivo de status
 * (RE5VK_DRIVER_STATUS) para o app mostrar. Ver docs/INTEGRACAO_DRIVERS_GPU.md.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "re5/log.h"
#include "re5/platform.h"
#include "re5/vk_loader.h"

#if defined(RE5_HOST_WINDOWS)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#include <pthread.h>
#endif

#if defined(RE5_HAS_ADRENOTOOLS)
#include <adrenotools/driver.h>
#include <unistd.h>
#include <vulkan/vulkan_core.h>
#endif

int re5_vk_format_dir_slash(char *dst, size_t cap, const char *src)
{
    if (!dst || cap < 2) return -1;
    dst[0] = '\0';
    if (!src || !*src) return -1;
    size_t len = strlen(src);
    int need_slash = (src[len - 1] != '/' && src[len - 1] != '\\');
    if (len + (size_t)need_slash + 1 > cap) return -1;
    memcpy(dst, src, len);
    if (need_slash) dst[len++] = '/';
    dst[len] = '\0';
    return 0;
}

static int valid_lib_name(const char *s)
{
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++)
        if (*p == '/' || *p == '\\') return 0;
    return 1;
}

void re5_vk_parse_driver_env(const char *driver_path, const char *driver_lib,
                             const char *hook_dir, const char *tmp_dir,
                             const char *redirect_dir, const char *turbo,
                             re5_vk_driver_cfg *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->turbo = (turbo && turbo[0] == '1');

    if (tmp_dir && *tmp_dir)
        re5_vk_format_dir_slash(out->tmp_dir, sizeof out->tmp_dir, tmp_dir);
    if (redirect_dir && *redirect_dir)
        re5_vk_format_dir_slash(out->redirect_dir, sizeof out->redirect_dir, redirect_dir);

    if (!driver_path || !*driver_path || !driver_lib || !*driver_lib || !hook_dir || !*hook_dir)
        return;
    if (!valid_lib_name(driver_lib) || strlen(driver_lib) >= sizeof out->driver_lib)
        return;
    if (re5_vk_format_dir_slash(out->driver_dir, sizeof out->driver_dir, driver_path) != 0)
        return;
    if (strlen(hook_dir) >= sizeof out->hook_dir)
        return;

    snprintf(out->driver_lib, sizeof out->driver_lib, "%s", driver_lib);
    snprintf(out->hook_dir, sizeof out->hook_dir, "%s", hook_dir);
    out->custom_requested = 1;
}

/* ---- utilidades puras (testadas em tests/unit/test_vk_loader.c) --------------------------------- */

static void copy_clean(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    if (!cap) return;
    for (; src && *src && n + 1 < cap; src++)
        dst[n++] = (*src == '\n' || *src == '\r' || *src == '=') ? ' ' : *src;
    dst[n] = '\0';
}

int re5_vk_status_format(char *dst, size_t cap, const re5_vk_status *st)
{
    if (!dst || !cap || !st || !st->state) return -1;
    char reason[96], driver[640], device[256];
    copy_clean(reason, sizeof reason, st->reason);
    copy_clean(driver, sizeof driver, st->driver);
    copy_clean(device, sizeof device, st->device);
    char api[32] = "";
    if (st->api)
        snprintf(api, sizeof api, "%u.%u.%u", (unsigned)(st->api >> 22), (unsigned)((st->api >> 12) & 0x3FF),
                 (unsigned)(st->api & 0xFFF));
    int n = snprintf(dst, cap, "state=%s\nreason=%s\ndriver=%s\ndevice=%s\napi=%s\n", st->state, reason, driver,
                     device, api);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

const char *re5_vk_path_tail(const char *path, int n)
{
    if (!path) return NULL;
    const char *p = path + strlen(path);
    while (p > path && (p[-1] == '/' || p[-1] == '\\')) p--;   /* barra final não conta */
    int seen = 0;
    while (p > path) {
        if (p[-1] == '/' || p[-1] == '\\') {
            if (++seen == n) return p;
        }
        p--;
    }
    return path;
}

int re5_vk_maps_has_path(const char *maps, const char *tail)
{
    if (!maps || !tail || !*tail) return 0;
    size_t tl = strlen(tail);
    for (const char *p = maps; (p = strstr(p, tail)) != NULL; p++) {
        char after = p[tl];
        int end_ok = (after == '\0' || after == '\n' || after == ' ');
        int start_ok = (p == maps || p[-1] == '/' || p[-1] == ' ' || p[-1] == '\n');
        if (end_ok && start_ok) return 1;
    }
    return 0;
}

static void status_write(const char *file, const re5_vk_status *st)
{
    if (!file || !*file) return;
    char buf[1536];
    int len = re5_vk_status_format(buf, sizeof buf, st);
    if (len < 0) return;
    char tmp[600];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", file) >= (int)sizeof tmp) return;
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int ok = fwrite(buf, 1, (size_t)len, f) == (size_t)len;
    ok = (fclose(f) == 0) && ok;
    if (ok && rename(tmp, file) != 0) ok = 0;
    if (!ok) remove(tmp);
}

/* ---- carregamento -------------------------------------------------------------------------------- */

static void *g_gipa;
static int   g_custom;

#if defined(RE5_HAS_ADRENOTOOLS)
/* Cria e destrói uma instância Vulkan de teste no driver recém-aberto: o libvulkan do Android só abre o
 * .so do driver na primeira chamada que precisa dele, e isto também confirma que há GPU e Vulkan >= 1.1.
 * Devolve NULL se tudo bem, ou o código de motivo. */
static const char *probe_driver(void *gipa_ptr, char *device, size_t device_cap, uint32_t *api)
{
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)gipa_ptr;
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    if (!create) return "probe_failed";
    VkApplicationInfo app = {0};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "re5-driver-probe";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    if (create(&ci, NULL, &inst) != VK_SUCCESS || !inst) return "probe_failed";

    PFN_vkDestroyInstance destroy = (PFN_vkDestroyInstance)gipa(inst, "vkDestroyInstance");
    PFN_vkEnumeratePhysicalDevices enumerate = (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties getprops =
        (PFN_vkGetPhysicalDeviceProperties)gipa(inst, "vkGetPhysicalDeviceProperties");
    const char *err = NULL;
    if (!destroy || !enumerate || !getprops) {
        err = "probe_failed";
    } else {
        VkPhysicalDevice pd[4];
        uint32_t n = 4;
        VkResult r = enumerate(inst, &n, pd);
        if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || n == 0) {
            err = "no_device";
        } else {
            VkPhysicalDeviceProperties p;
            getprops(pd[0], &p);
            snprintf(device, device_cap, "%s", p.deviceName);
            *api = p.apiVersion;
            if (p.apiVersion < VK_API_VERSION_1_1) err = "api_too_old";
        }
    }
    if (destroy) destroy(inst, NULL);
    return err;
}

/* 1 se /proc/self/maps mapeia o caminho `tail` (últimos componentes do driver). */
static int driver_is_mapped(const char *tail)
{
    FILE *f = fopen("/proc/self/maps", "rb");
    if (!f) return 0;
    size_t cap = 1u << 20, len = 0;
    char *buf = (char *)malloc(cap);
    int found = 0;
    while (buf) {
        size_t n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) break;
        if (len + 1 >= cap) {
            if (cap >= (16u << 20)) break;
            char *bigger = (char *)realloc(buf, cap * 2);
            if (!bigger) break;
            buf = bigger;
            cap *= 2;
        }
    }
    if (buf) {
        buf[len] = '\0';
        found = re5_vk_maps_has_path(buf, tail);
        free(buf);
    }
    fclose(f);
    return found;
}

/* Abre o driver customizado e o confirma. Devolve o gipa, ou NULL com o código do motivo. */
static void *load_custom_driver(const re5_vk_driver_cfg *cfg, const char **reason, char *device, size_t device_cap,
                                uint32_t *api)
{
    char path[1100];

    /* 1. Os 4 ganchos do adrenotools precisam estar no nativeLibraryDir (APK com useLegacyPackaging). */
    static const char *const hooks[] = {"libhook_impl.so", "libmain_hook.so", "libfile_redirect_hook.so",
                                        "libgsl_alloc_hook.so"};
    for (size_t i = 0; i < sizeof hooks / sizeof hooks[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", cfg->hook_dir, hooks[i]);
        if (access(path, R_OK) != 0) {
            RE5_WARN("vk", "gancho '%s' ausente em %s: o APK precisa de useLegacyPackaging", hooks[i], cfg->hook_dir);
            *reason = "hooks_missing";
            return NULL;
        }
    }

    /* 2. O arquivo do driver precisa existir e ser legível. */
    snprintf(path, sizeof path, "%s%s", cfg->driver_dir, cfg->driver_lib);
    if (access(path, R_OK) != 0) {
        RE5_WARN("vk", "driver '%s' não encontrado ou ilegível", path);
        *reason = "driver_missing";
        return NULL;
    }

    int flags = ADRENOTOOLS_DRIVER_CUSTOM;
    const char *redir = NULL;
    if (cfg->redirect_dir[0]) {
        flags |= ADRENOTOOLS_DRIVER_FILE_REDIRECT;
        redir = cfg->redirect_dir;
    }
    const char *tmp = cfg->tmp_dir[0] ? cfg->tmp_dir : NULL;
    void *lib = adrenotools_open_libvulkan(RTLD_NOW, flags, tmp, cfg->hook_dir, cfg->driver_dir, cfg->driver_lib,
                                           redir, NULL);
    if (!lib) {
        RE5_WARN("vk", "adrenotools_open_libvulkan falhou (hookDir=%s driver=%s)", cfg->hook_dir, path);
        *reason = "open_failed";
        return NULL;
    }
    void *gipa = dlsym(lib, "vkGetInstanceProcAddr");
    if (!gipa) {
        RE5_WARN("vk", "o libvulkan do adrenotools não expôs vkGetInstanceProcAddr");
        dlclose(lib);
        *reason = "no_gipa";
        return NULL;
    }

    /* 3. Confirmação: instância de teste (carrega o driver) e conferência do mapa de memória. */
    const char *perr = probe_driver(gipa, device, device_cap, api);
    if (perr) {
        RE5_WARN("vk", "a instância de teste no driver customizado falhou: %s", perr);
        *reason = perr;
        return NULL;
    }
    const char *trust = getenv("RE5VK_DRIVER_TRUST");   /* re5_env.txt: pula só a conferência do mapa (diagnóstico) */
    if (trust && trust[0] == '1') {
        RE5_WARN("vk", "RE5VK_DRIVER_TRUST=1: conferência do /proc/self/maps desligada (GPU: %s)", device);
    } else if (!driver_is_mapped(re5_vk_path_tail(path, 3))) {
        RE5_WARN("vk", "'%s' não aparece em /proc/self/maps: o gancho voltou ao driver do sistema (GPU: %s)", path,
                 device);
        *reason = "not_mapped";
        return NULL;
    }
    return gipa;
}
#endif /* RE5_HAS_ADRENOTOOLS */

static void init_loader_impl(void)
{
    re5_vk_driver_cfg cfg;
    const char *env_path = getenv("RE5VK_DRIVER_PATH");
    const char *env_lib  = getenv("RE5VK_DRIVER_LIB");
    const char *status_file = getenv("RE5VK_DRIVER_STATUS");
    re5_vk_parse_driver_env(env_path, env_lib, getenv("RE5VK_HOOK_DIR"),
                            getenv("RE5VK_DRIVER_TMP"), getenv("RE5VK_DRIVER_REDIRECT"),
                            getenv("RE5VK_ADRENO_TURBO"), &cfg);

#if defined(RE5_HAS_ADRENOTOOLS)
    if (cfg.turbo) {
        adrenotools_set_turbo(true);
        RE5_INFO("vk", "Adreno Turbo GPU ativado (KGSL_PROP_PWRCTRL=0)");
    }

    if (cfg.custom_requested) {
        char shown[700];
        snprintf(shown, sizeof shown, "%s%s", cfg.driver_dir, cfg.driver_lib);
        re5_vk_status st = {"loading", "", shown, "", 0};
        status_write(status_file, &st);   /* se o processo morrer daqui em diante, o app vê "loading" */

        const char *reason = "open_failed";
        char device[256] = "";
        uint32_t api = 0;
        void *gipa = load_custom_driver(&cfg, &reason, device, sizeof device, &api);
        if (gipa) {
            g_gipa = gipa;
            g_custom = 1;
            st.state = "custom";
            st.device = device;
            st.api = api;
            status_write(status_file, &st);
            RE5_INFO("vk", "driver Vulkan customizado em uso: %s (%s, Vulkan %u.%u.%u)", shown, device,
                     (unsigned)(api >> 22), (unsigned)((api >> 12) & 0x3FF), (unsigned)(api & 0xFFF));
            return;
        }
        st.state = "fallback";
        st.reason = reason;
        status_write(status_file, &st);
        RE5_WARN("vk", "driver customizado '%s' NÃO foi usado (motivo: %s); voltando ao driver do sistema", shown,
                 reason);
    } else if ((env_path && *env_path) || (env_lib && *env_lib)) {
        re5_vk_status st = {"fallback", "env_invalid", env_path ? env_path : "", "", 0};
        status_write(status_file, &st);
        RE5_WARN("vk", "variáveis de driver customizado incompletas/inválidas; usando driver do sistema");
    }
#else
    if ((env_path && *env_path) || (env_lib && *env_lib)) {
        re5_vk_status st = {"fallback", "no_adrenotools", env_path ? env_path : "", "", 0};
        status_write(status_file, &st);
        RE5_WARN("vk", "driver customizado pedido, mas este build não tem adrenotools; usando driver do sistema");
    }
#endif

#if defined(RE5_HOST_WINDOWS)
    HMODULE lib = LoadLibraryA("vulkan-1.dll");
    if (lib) g_gipa = (void *)GetProcAddress(lib, "vkGetInstanceProcAddr");
#elif defined(RE5_HOST_ANDROID)
    void *lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (lib) g_gipa = dlsym(lib, "vkGetInstanceProcAddr");
#else
    void *lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (lib) g_gipa = dlsym(lib, "vkGetInstanceProcAddr");
#endif
}

#if defined(RE5_HOST_WINDOWS)
static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK win_once_cb(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx;
    init_loader_impl();
    return TRUE;
}
#else
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
#endif

void *re5_vk_get_instance_proc_addr(void)
{
#if defined(RE5_HOST_WINDOWS)
    InitOnceExecuteOnce(&g_once, win_once_cb, NULL, NULL);
#else
    pthread_once(&g_once, init_loader_impl);
#endif
    return g_gipa;
}

int re5_vk_is_custom_driver(void)
{
    (void)re5_vk_get_instance_proc_addr();
    return g_custom;
}
