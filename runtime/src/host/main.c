/*
 * main.c - executável host `re5`: carrega o re5dx9.exe e roda o código gerado.
 *
 *   re5 [--exe PATH] [--game-dir DIR] [--user-dir DIR] [--census] [--missing]
 *
 *   --exe       executável limpo do jogo (padrão: re5dx9.clean.exe ao lado do re5.exe, senão
 *               bin_input/re5dx9.clean.exe do repositório)
 *   --game-dir  pasta de instalação com nativePC/ (padrão: pasta do --exe)
 *   --census    só carrega a imagem e imprime quantos imports têm HLE
 *   --missing   com --census, lista os imports que faltam
 *
 * Sequência: memória do guest -> thunks -> imagem em 0x00400000 (IAT ligada
 * a thunks) -> PEB -> thread principal do guest numa thread do host com pilha
 * grande -> entry point (WinMainCRTStartup) pelo dispatch.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include "re5/runtime.h"
#include "re5/d3d9_bridge.h"
#include "re5/port_config.h"

#define HOST_STACK_BYTES ((size_t)256 << 20)   /* o código gerado aninha uma chamada C por chamada do guest */
#define GUEST_MAIN_STACK (64u << 20)

typedef struct {
    uint32_t entry;
    uint32_t result;
    int      ok;
} main_args;

static void guest_main(void *p)
{
    main_args *a = p;
    re5_thread *t = re5_thread_attach(GUEST_MAIN_STACK);
    if (!t) {
        RE5_ERROR("host", "sem memória do guest para a thread principal");
        return;
    }
    t->start_va = a->entry;
    t->is_main = 1;
#if defined(__ANDROID__)
    /* O ART renomeia para "Thread-N" a thread nativa que se anexa à JVM sem nome (o SDL anexa
     * esta no primeiro JNI dela). Anexada antes, o nome abaixo fica, e o android_perf.py e o
     * RE5_FPS_LOG a contam como re5-main (nos logs de 07/11 aparecia como Thread-2). */
    (void)SDL_AndroidGetJNIEnv();
#endif
    re5_thread_set_host_name("re5-main");
    re5_guest_lock();
    a->result = re5_guest_call(t, a->entry, 0, NULL);
    re5_guest_unlock();
    a->ok = 1;
}

/* re5_env.txt (na pasta do jogo, ou em RE5_ENV_FILE): uma linha CHAVE=VALOR por variável
 * RE5_*, '#' começa comentário. É como o launcher do Android passa as chaves de
 * desempenho/diagnóstico ao runtime (PLANO_MESTRE_OTIMIZACAO, fase A0); no PC serve para
 * fixar uma configuração de teste. Variável já presente no ambiente tem prioridade. */
static void load_env_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\r' || *p == '\n' || !*p) continue;
        char *eq = strchr(p, '=');
        if (!eq || eq == p) continue;
        *eq = 0;
        char *key = p, *val = eq + 1;
        for (char *e = eq - 1; e >= key && (*e == ' ' || *e == '\t'); e--) *e = 0;
        val[strcspn(val, "\r\n")] = 0;
        /* só as chaves do projeto (RE5VK_* é o backend Vulkan nativo: antes ficava de fora, e as
         * chaves de diagnóstico dele no re5_env.txt eram ignoradas sem aviso) */
        if (strncmp(key, "RE5_", 4) && strncmp(key, "RE5VK_", 6) && strncmp(key, "RE5VK2_", 7) &&
            strncmp(key, "DXVK_", 5)) {
            fprintf(stderr, "[host] %s: chave ignorada (fora de RE5_/RE5VK_/RE5VK2_/DXVK_): %s\n", path, key);
            continue;
        }
        if (getenv(key)) continue;
#ifdef _WIN32
        _putenv_s(key, val);
#else
        setenv(key, val, 0);
#endif
        n++;
    }
    fclose(f);
    fprintf(stderr, "[host] %s: %d variável(is) de ambiente\n", path, n);
}

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

/* Aberto com dois cliques (sem o executar_recompilado.bat) a pasta atual é a do re5.exe
 * (build/windows-x64), onde não há bin_input/. Sobe a partir da pasta do executável até achar
 * bin_input/re5dx9.clean.exe e muda para lá, o mesmo que o .bat faz com `cd /d "%~dp0"`. */
static void find_repo_root(const char *rel_exe)
{
    if (file_exists(rel_exe)) return;
    char *base = SDL_GetBasePath();
    if (!base) return;
    char dir[1024], probe[1100];
    snprintf(dir, sizeof dir, "%s", base);
    SDL_free(base);
    for (int up = 0; up < 6; up++) {
        size_t n = strlen(dir);
        while (n && (dir[n - 1] == '/' || dir[n - 1] == '\\')) dir[--n] = 0;
        snprintf(probe, sizeof probe, "%s/%s", dir, rel_exe);
        if (file_exists(probe)) {
#ifdef _WIN32
            if (_chdir(dir) == 0)
#else
            if (chdir(dir) == 0)
#endif
                fprintf(stderr, "[host] pasta do projeto: %s\n", dir);
            return;
        }
        char *s = strrchr(dir, '/'), *b = strrchr(dir, '\\');
        if (b > s) s = b;
        if (!s) return;
        *s = 0;
    }
}

static void usage(void)
{
    fprintf(stderr, "uso: re5 [--exe PATH] [--game-dir DIR] [--user-dir DIR] [--census [--missing]]\n");
}

static int re5_main_entry(int argc, char **argv)
{
    const char *exe = "bin_input/re5dx9.clean.exe", *game_dir = NULL, *user_dir = NULL;
    int census = 0, missing = 0, exe_given = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--exe") && i + 1 < argc) { exe = argv[++i]; exe_given = 1; }
        else if (!strcmp(argv[i], "--game-dir") && i + 1 < argc) game_dir = argv[++i];
        else if (!strcmp(argv[i], "--user-dir") && i + 1 < argc) user_dir = argv[++i];
        else if (!strcmp(argv[i], "--census")) census = 1;
        else if (!strcmp(argv[i], "--missing")) missing = 1;
        else { usage(); return 2; }
    }

    char dir[1024];
    static char beside[1100];
    if (!exe_given) {
        /* Instalação do jogador: re5.exe dentro da pasta do jogo, ao lado do re5dx9.clean.exe e da
         * nativePC_MT. Então a pasta do próprio executável é a pasta do jogo. */
        char *base = SDL_GetBasePath();
        if (base) {
            snprintf(beside, sizeof beside, "%sre5dx9.clean.exe", base);
            SDL_free(base);
            if (file_exists(beside)) {
                exe = beside;
                exe_given = 1;
            }
        }
    }
    if (!exe_given) {
        find_repo_root(exe);
        /* Os dados do jogo ficam em bin_input/game (o que o .bat passa em --game-dir). */
        struct stat sb;
        if (!game_dir && stat("bin_input/game/nativePC_MT", &sb) == 0 && S_ISDIR(sb.st_mode)) game_dir = "bin_input/game";
    }
    if (!game_dir) {
        snprintf(dir, sizeof dir, "%s", exe);
        char *slash = strrchr(dir, '/');
        if (slash) *slash = 0; else snprintf(dir, sizeof dir, ".");
        game_dir = dir;
    }
    {
        /* re5_port.ini (menu do jogo e launcher): vale mais que o re5_env.txt, que o launcher regera a
         * cada partida, e menos que uma variável já posta no ambiente (re5/port_config.h). Antes do
         * re5_env.txt de propósito: o que o jogador escolheu no menu não pode ser desfeito por ele. */
        char portf[1100];
        const char *pe = getenv("RE5_PORT_FILE");
        if (pe && *pe) snprintf(portf, sizeof portf, "%s", pe);
        else snprintf(portf, sizeof portf, "%s/re5_port.ini", game_dir);
        if (re5_port_load(portf) == 0)
            fprintf(stderr, "[host] %s: %d variável(is) de ambiente\n", portf, re5_port_apply_env());
    }
    {
        char envf[1100];
        const char *e = getenv("RE5_ENV_FILE");
        if (e && *e) snprintf(envf, sizeof envf, "%s", e);
        else snprintf(envf, sizeof envf, "%s/re5_env.txt", game_dir);
        load_env_file(envf);
    }

    SDL_SetMainReady();
    /* Antes de qualquer janela: sem isto, com escala de tela != 100% o Windows estica a imagem
     * (borrada) e o original, que tem a marca HIGHDPIAWARE, desenha nítido. */
    if (!re5_host_dpi_aware())
        fprintf(stderr, "[host] o processo não ficou ciente do DPI: com escala de tela a imagem sai esticada\n");
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
    if (re5_runtime_init() != 0) return 1;

    re5_vfs_init(game_dir, user_dir);

    re5_image img;
    const char *err = NULL;
    if (re5_image_load(exe, &img, &err) != 0) {
        RE5_ERROR("host", "%s: %s", exe, err);
        /* Com dois cliques o console fecha junto: o erro precisa aparecer numa janela. */
        char msg[1400];
        snprintf(msg, sizeof msg, "%s: %s\n\nRode pelo executar_recompilado.bat ou passe --exe e --game-dir.", exe, err);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "re5-recompiled", msg, NULL);
        return 1;
    }
    if (census) {
        re5_import_census_print(stdout, missing);
        return 0;
    }
    if (re5_lifted_count == 0) {
        RE5_ERROR("host", "nenhum código gerado foi linkado (generated/src vazio). "
                          "Rode a Fase 2: scripts/run_lift.py catalog && scripts/run_lift.py lift, e recompile.");
        return 3;
    }
    if (re5_process_init(img.base) != 0) return 1;

    main_args a = {img.entry, 0, 0};
    if (re5_host_thread_run(guest_main, &a, HOST_STACK_BYTES) != 0 || !a.ok) {
        RE5_ERROR("host", "a thread principal do guest não terminou normalmente");
        return 1;
    }
    RE5_INFO("host", "entry point retornou 0x%08X", a.result);
    return (int)a.result;
}

int main(int argc, char **argv)
{
    return re5_main_entry(argc, argv);
}

int SDL_main(int argc, char **argv)
{
    return re5_main_entry(argc, argv);
}
