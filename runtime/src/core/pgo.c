/*
 * pgo.c - perfil de compilação (PGO) do Clang no Android: gravação no aparelho.
 *
 * O build de treino (cmake -DRE5_PGO=gen com o Clang do NDK) conta quantas vezes cada trecho roda. O normal do
 * Clang é gravar isso na saída do processo, mas o app é encerrado pelo Android: aqui uma thread grava de tempos
 * em tempos, sempre o acumulado, num arquivo provisório que só vira o definitivo depois de completo.
 *
 *   RE5_PGO_OUT=<pasta>   padrão: files/pgo na pasta do app (Android/data/<pacote>/files/pgo), que o adb lê
 *   RE5_PGO_DUMP_S=<n>    segundos entre gravações (padrão 30)
 *
 * scripts/pgo_android.py puxa, junta (llvm-profdata) e diz como compilar com RE5_PGO=use.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "re5/log.h"
#include "re5/runtime.h"
#include "re5/stats.h"
#include "re5/thread.h"

#if defined(RE5_PGO_CLANG_GEN)

#include <sys/stat.h>
#include <unistd.h>

#include <SDL2/SDL.h>

#include "host_sync.h"

/* compiler-rt (libclang_rt.profile) */
extern int  __llvm_profile_write_file(void);
extern void __llvm_profile_set_filename(const char *name);

static char g_part[1024], g_final[1024];

static void pgo_main(void *arg)
{
    uint32_t secs = (uint32_t)(uintptr_t)arg;
    for (uint32_t n = 1;; n++) {
        re5_host_sleep_ms(secs * 1000u);
        uint64_t t0 = re5_stat_now_ns();
        int bad = __llvm_profile_write_file() || rename(g_part, g_final);
        struct stat st;
        if (bad || stat(g_final, &st)) RE5_ERROR("pgo", "não consegui gravar o perfil em %s", g_final);
        else if (n <= 3 || n % 10 == 0)
            RE5_INFO("pgo", "perfil gravado (%u): %s, %lld KB em %.0f ms", n, g_final, (long long)st.st_size >> 10,
                     (double)(re5_stat_now_ns() - t0) / 1e6);
    }
}

void re5_pgo_init(void)
{
    static int once;
    if (once++) return;
    const char *dir = getenv("RE5_PGO_OUT"), *s = getenv("RE5_PGO_DUMP_S");
    char def[768];
    if (!dir || !*dir) {
#if defined(__ANDROID__)
        const char *ext = SDL_AndroidGetExternalStoragePath();
        snprintf(def, sizeof def, "%s/pgo", ext ? ext : ".");
#else
        snprintf(def, sizeof def, "pgo");
#endif
        dir = def;
    }
    long secs = s && *s ? strtol(s, NULL, 10) : 30;
    if (secs < 1) secs = 1;
#if defined(_WIN32)
    mkdir(dir);
#else
    mkdir(dir, 0775);
#endif
    snprintf(g_part, sizeof g_part, "%s/re5_%d.part", dir, (int)getpid());
    snprintf(g_final, sizeof g_final, "%s/re5_%d.profraw", dir, (int)getpid());
    __llvm_profile_set_filename(g_part);
    RE5_INFO("pgo", "BUILD DE TREINO do PGO (lento, só para gravar o perfil): %s a cada %ld s", g_final, secs);
    if (re5_host_thread_start(pgo_main, (void *)(uintptr_t)secs, 1u << 20) != 0)
        RE5_ERROR("pgo", "sem a thread de gravação do perfil");
}

#else

void re5_pgo_init(void)
{
#if defined(RE5_PGO_CLANG_USE)
    RE5_INFO("pgo", "compilado com o perfil %s (RE5_PGO=use)", RE5_PGO_CLANG_USE);
#else
    RE5_INFO("pgo", "compilado sem perfil (RE5_PGO=off)");
#endif
}

#endif
