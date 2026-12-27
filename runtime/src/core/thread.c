/*
 * thread.c - threads do guest, TEB/PEB e lock do guest (ver re5/thread.h).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "re5/perf_hint.h"
#include "re5/d3d9_bridge.h"
#include "re5/fast_tls.h"
#include "re5/guest_memory.h"
#include "re5/image.h"
#include "re5/log.h"
#include "re5/runtime.h"
#include "re5/stats.h"
#include "re5/thread.h"
#include "re5/thunks.h"
#include "host_sync.h"

#if !defined(RE5_HOST_WINDOWS)
#include <pthread.h>
#endif
#if defined(__linux__)
#include <dirent.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

static uint32_t g_peb;
static uint32_t g_next_tid = 0x1004;
static re5_mutex g_tid_mu, g_susp_mu;
static re5_cond g_susp_cv;
static re5_mutex g_lk;      /* fila do lock do guest (ver re5_guest_lock) */
static re5_cond g_lk_cv;
static re5_mutex g_hle_mu;   /* lock do HLE no modo RE5_GUEST_LOCK=hle: protege g_hle_held */
static re5_cond g_hle_cv;
/* Cada um na sua linha de cache (64 B): g_hle_held e g_holder sao escritos a cada lock/unlock por quem disputa
 * (principal e render, cerca de um milhao de vezes por segundo) e g_hle_waiting e lido a cada unlock; juntos
 * (ou ao lado de g_hle_mu/g_lk) trocavam a linha entre os nucleos (false sharing; re5_guest_unlock_as era
 * 14,9% da thread de render no perfil de 23/11). */
static int g_hle_held __attribute__((aligned(64)));
static int g_hle_waiting __attribute__((aligned(64)));
static char g_hle_pad[64] __attribute__((unused));   /* nada divide a linha de g_hle_waiting */
static int g_ready;
RE5_TLS_PTR(re5_thread *, t_self)   /* re5/fast_tls.h: no MinGW, sem o __emutls_get_address */

#if defined(_WIN32) && defined(__GNUC__) && defined(__x86_64__)
uint32_t re5_tls_alloc_slow(volatile uint32_t *slot)
{
    DWORD i = TlsAlloc();
    if (i == TLS_OUT_OF_INDEXES) re5_fatal("thread", "TlsAlloc falhou: sem slot de TLS do Windows");
    uint32_t want = (uint32_t)i + 1u;
    uint32_t prev = (uint32_t)InterlockedCompareExchange((volatile LONG *)slot, (LONG)want, 0);
    if (prev) {   /* outra thread alocou primeiro */
        TlsFree(i);
        return prev;
    }
    return want;
}
#endif

/* Threads do guest vivas, para o watchdog. */
#define MAX_THREADS 256
static re5_thread *g_threads[MAX_THREADS];

int re5_stats_on;
_Static_assert(RE5_ST_N <= sizeof ((re5_thread *)0)->stats / sizeof(uint64_t), "re5_thread.stats pequeno");
static uint64_t g_stat_host[RE5_ST_N];      /* threads do host sem re5_thread (atômico) */
static uint64_t g_stat_retired[RE5_ST_N];   /* threads do guest que já saíram (sob g_tid_mu) */

void re5_stat_add_thread(int which, uint64_t n)
{
    re5_thread *t = t_self_get();
    if (t) t->stats[which] += n;
    else __atomic_fetch_add(&g_stat_host[which], n, __ATOMIC_RELAXED);
}

uint64_t re5_stat_total(int which)
{
    uint64_t n = __atomic_load_n(&g_stat_host[which], __ATOMIC_RELAXED) + g_stat_retired[which];
    for (int i = 0; i < MAX_THREADS; i++) {
        re5_thread *t = g_threads[i];
        if (t) n += t->stats[which];   /* leitura sem trava: ordem de grandeza */
    }
    return n;
}

uint64_t re5_stat_dispatches(void)
{
    uint64_t n = 0;
    for (int i = 0; i < MAX_THREADS; i++) {
        re5_thread *t = g_threads[i];
        if (t && t->trail_pos) n += *t->trail_pos;
    }
    return n;
}

static void ensure_init(void)
{
    if (!g_ready) {
        re5_mutex_init(&g_tid_mu);
        re5_mutex_init(&g_lk);
        re5_cond_init(&g_lk_cv);
        re5_mutex_init(&g_susp_mu);
        re5_cond_init(&g_susp_cv);
        re5_mutex_init(&g_hle_mu);
        re5_cond_init(&g_hle_cv);
        g_ready = 1;
    }
}

static void w32(uint32_t va, uint32_t v) { memcpy(re5_g2h(va), &v, 4); }
static uint32_t r32(uint32_t va) { uint32_t v; memcpy(&v, re5_g2h(va), 4); return v; }

int re5_process_init(uint32_t image_base)
{
    ensure_init();
    if (g_peb) return 0;
    g_peb = re5_mem_alloc(RE5_PEB_SIZE, RE5_PAGE_READWRITE, "peb");
    if (!g_peb) return -1;
    w32(g_peb + RE5_PEB_IMAGE_BASE, image_base);
    /* BeingDebugged = 0, NtGlobalFlag = 0: a memória já vem zerada. ProcessHeap
     * é preenchido pelo HLE do kernel32 quando o heap do processo existir. */
    return 0;
}

uint32_t re5_process_peb(void) { return g_peb; }

/* MXCSR inicial de uma thread do guest. O Windows dá 0x1F80 (sem FTZ/DAZ), mas
 * as consultas e o solver do Havok geram subnormais em contatos quase tangentes
 * (degraus, cantos) e cada operação SSE com subnormal custa ~100 ciclos no host.
 * FTZ (bit 15) + DAZ (bit 6) os zeram; cpu_ldmxcsr leva os dois ao SSE (ou ao
 * FPCR.FZ no ARM64) da thread que chama, que é a do guest. RE5_FTZ=0 volta ao
 * padrão do Windows, para comparar. */
uint32_t re5_guest_mxcsr_default(void)
{
    const char *e = getenv("RE5_FTZ");
    return e && *e == '0' ? 0x1F80u : 0x9FC0u;
}

re5_thread *re5_thread_attach(uint32_t stack_bytes)
{
    ensure_init();
    if (t_self_get()) return t_self_get();
    re5_thread *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->stack_lo = re5_mem_alloc(stack_bytes, RE5_PAGE_READWRITE, "pilha");
    t->teb = re5_mem_alloc(RE5_TEB_SIZE, RE5_PAGE_READWRITE, "teb");
    if (!t->stack_lo || !t->teb) {
        if (t->stack_lo) re5_mem_free(t->stack_lo);
        if (t->teb) re5_mem_free(t->teb);
        free(t);
        return NULL;
    }
    t->stack_hi = t->stack_lo + ((stack_bytes + RE5_MEM_GRANULARITY - 1) & ~(RE5_MEM_GRANULARITY - 1));
    re5_mutex_lock(&g_tid_mu);
    t->tid = g_next_tid;
    g_next_tid += 4;
    re5_mutex_unlock(&g_tid_mu);

    w32(t->teb + RE5_TEB_SEH, 0xFFFFFFFFu);          /* fim da cadeia SEH */
    w32(t->teb + RE5_TEB_STACK_HI, t->stack_hi);
    w32(t->teb + RE5_TEB_STACK_LO, t->stack_lo);
    w32(t->teb + RE5_TEB_SELF, t->teb);
    w32(t->teb + RE5_TEB_PID, RE5_GUEST_PID);
    w32(t->teb + RE5_TEB_TID, t->tid);
    w32(t->teb + RE5_TEB_PEB, g_peb);

    t->cpu.esp = t->stack_hi - 16;   /* folga para quem lê acima do topo */
    t->cpu.fs_base = t->teb;
    t->cpu.fs = 0x3B;
    t->cpu.cs = 0x23;
    t->cpu.ds = t->cpu.es = t->cpu.ss = 0x2B;
    t->cpu.fpu_cw = 0x027F;          /* o do Windows numa thread nova: RC = mais próximo, 53 bits */
    cpu_ldmxcsr(&t->cpu, re5_guest_mxcsr_default());   /* exceções mascaradas, FTZ/DAZ */
    re5_dispatch_trail_ref(&t->trail_pos, &t->trail);
    static int cpu_local = -1;
    if (cpu_local < 0) {
        const char *e = getenv("RE5_CPU_LOCAL");
        cpu_local = e && *e && *e != '0';
        RE5_INFO("thread", "thread e trilha %s (RE5_CPU_LOCAL=%d)", cpu_local ? "lidas da CPU do jogo" : "lidas do TLS", cpu_local);
    }
    if (cpu_local) {
        t->cpu.host_thread = t;
        t->cpu.host_trail = re5_dispatch_trail_block();
    }
#if defined(RE5_HOST_WINDOWS)
    HANDLE h = NULL;
    if (DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h,
                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION, FALSE, 0))
        t->host = h;
#elif defined(__linux__)
    t->host_tid = (int)syscall(SYS_gettid);
#endif
    re5_mutex_lock(&g_tid_mu);
    for (int i = 0; i < MAX_THREADS; i++) {
        if (!g_threads[i]) {
            g_threads[i] = t;
            break;
        }
    }
    re5_mutex_unlock(&g_tid_mu);
    t_self_set(t);
    RE5_DEBUG("thread", "tid 0x%X: pilha 0x%08X-0x%08X, teb 0x%08X", t->tid, t->stack_lo, t->stack_hi, t->teb);
    return t;
}

void re5_thread_detach(void)
{
    re5_thread *t = t_self_get();
    if (!t) return;
    re5_mutex_lock(&g_tid_mu);
    for (int i = 0; i < MAX_THREADS; i++)
        if (g_threads[i] == t) g_threads[i] = NULL;
    for (int w = 0; w < RE5_ST_N; w++) g_stat_retired[w] += t->stats[w];
    re5_mutex_unlock(&g_tid_mu);
#if defined(RE5_HOST_WINDOWS)
    if (t->host) CloseHandle((HANDLE)t->host);
#endif
    re5_mem_free(t->stack_lo);
    re5_mem_free(t->teb);
    free(t);
    t_self_set(NULL);
}

re5_thread *re5_thread_current(void) { return t_self_get(); }

void re5_thread_set_host_name(const char *name)
{
#if defined(RE5_HOST_WINDOWS)
    /* SetThreadDescription existe a partir do Windows 10 1607: pega pelo GetProcAddress. */
    typedef HRESULT(WINAPI * set_desc_fn)(HANDLE, PCWSTR);
    static set_desc_fn set_desc;
    static int looked;
    if (!looked) {
        set_desc = (set_desc_fn)(void (*)(void))GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetThreadDescription");
        looked = 1;
    }
    if (!set_desc) return;
    wchar_t w[64];
    size_t i = 0;
    for (; name[i] && i < 63; i++) w[i] = (wchar_t)(unsigned char)name[i];
    w[i] = 0;
    set_desc(GetCurrentThread(), w);
#elif defined(__linux__) || defined(__ANDROID__)
    char n[16];
    snprintf(n, sizeof n, "%s", name);
    pthread_setname_np(pthread_self(), n);
#else
    (void)name;
#endif
}

uint32_t re5_guest_call(re5_thread *t, uint32_t va, int argc, const uint32_t *argv)
{
    CPU *c = &t->cpu;
    uint32_t saved_esp = c->esp;
    for (int i = argc - 1; i >= 0; i--) push32(c, argv[i]);
    push32(c, RE5_RETURN_TO_HOST);
    /* RE5_GUEST_LOCK=hle: código do guest chamado de dentro de um handler (WndProc,
     * IStream, início de thread...) roda sem o lock, como qualquer outro. */
    int depth = re5_guest_lock_mode_hle() && t == t_self_get() ? re5_guest_lock_release_all() : 0;
    dispatch(c, va);
    if (depth) re5_guest_lock_reacquire(depth);
    c->esp = saved_esp;
    return c->eax;
}

void re5_set_last_error(uint32_t err)
{
    if (t_self_get()) w32(t_self_get()->teb + RE5_TEB_LAST_ERROR, err);
}

uint32_t re5_get_last_error(void) { return t_self_get() ? r32(t_self_get()->teb + RE5_TEB_LAST_ERROR) : 0; }

/* ---- lock do guest ---- */

/* Suspensa (SuspendThread), a thread espera aqui sem o lock do guest. */
static void wait_resumed(re5_thread *t)
{
    /* Quase nunca suspensa: sem o mutex global no caminho comum (cada thunk com lock
     * passava aqui). Uma suspensão que chegue logo depois é vista no ponto de
     * suspensão do re5_guest_lock, que relê t->suspend com o lock na mão. */
    if (__atomic_load_n(&t->suspend, __ATOMIC_ACQUIRE) <= 0) return;
    re5_mutex_lock(&g_susp_mu);
    while (t->suspend > 0) re5_cond_wait_ms(&g_susp_cv, &g_susp_mu, 0xFFFFFFFFu);
    re5_mutex_unlock(&g_susp_mu);
}

/* O lock do guest é uma fila por senha (FIFO). Um CRITICAL_SECTION não é
 * justo: medido no RE5 com o watchdog, uma thread num laço de espera do jogo
 * (EnterCriticalSection/LeaveCriticalSection sem nunca bloquear) ficava com o
 * lock por minutos e todas as outras - a principal, dona da janela, inclusive -
 * paravam ("não respondendo"). Com a fila, quem solta o lock vai para o fim. */
static uint64_t g_next_ticket, g_serving;
static volatile int g_waiting;          /* threads na fila, sem a vez */
static volatile uint64_t g_turn_ns;     /* quando a dona atual pegou a vez */
RE5_TLS_PTR(int *, t_anon_depth)   /* threads do host sem re5_thread */
static re5_thread *volatile g_holder __attribute__((aligned(64)));   /* quem tem o lock agora (RE5_PROFILE: quem faz os outros esperarem) */
typedef void (*pump_fn)(void);
RE5_TLS_PTR(pump_fn, t_pump)   /* re5_thread_set_lock_wait_pump */

#define QUANTUM_NS 2000000ull   /* 2 ms de código do guest antes de dar a vez a quem espera */

/* Modo do lock (RE5_GUEST_LOCK, config runtime.guest_lock):
 *   global  o lock serializa todo o código do guest (fila justa + preempção);
 *   hle     o código do guest roda em paralelo e o lock protege só os handlers
 *           do HLE: re5_thunk_invoke o pega, re5_guest_call o solta. Seguro num
 *           host x86-64 (TSO no hardware) porque o RE5 não tem atômicos em linha:
 *           toda a sincronização dele passa por imports do kernel32.
 * Padrão: hle no x86-64; global nos outros (ARM64 tem memória fraca: etapa 6.2). */
static int g_mode = -1;

int re5_guest_lock_mode_hle(void)
{
    if (g_mode < 0) {
        ensure_init();
        const char *e = getenv("RE5_GUEST_LOCK");
#if defined(__x86_64__) || defined(_M_X64)
        int hle = !e || strcmp(e, "hle") == 0;
#else
        int hle = e && strcmp(e, "hle") == 0;
#endif
        if (e && !hle && strcmp(e, "global") != 0) re5_fatal("thread", "RE5_GUEST_LOCK=%s: use global ou hle", e);
#ifdef RE5_CALL_NO_SAFEPOINT
        /* Sem o ponto de preempção nas chamadas diretas, o modo global ficaria sem revezar as
         * threads num trecho só de chamadas diretas: falha alto em vez de travar (D8). */
        if (!hle) re5_fatal("thread", "build com RE5_CALL_SAFEPOINT=OFF só roda com RE5_GUEST_LOCK=hle");
#endif
        g_mode = hle;
        RE5_INFO("thread", "lock do guest: %s", hle ? "hle (código do guest em paralelo)" : "global (serializado)");
    }
    return g_mode;
}

/* Modo hle: uma flag com mutex e variável de condição do host (as posses são
 * curtas). Quem espera acorda quando o lock é solto; a thread da janela não
 * pode parar sem tratar mensagens e acorda também a cada 10 ms para bombear.
 * Antes ela tentava, cedia e dormia 1 ms em laço: medido no demo do jogo
 * (RE5_PROFILE), 7% das amostras eram threads esperando com o lock livre. */
/* Caminho rápido (2026-11-03): lock livre = um CAS, soltar = um store, e o mutex só
 * entra quando há disputa. RE5_PROFILE no benchmark: 2,9% das amostras eram threads
 * "esperando" com o lock livre - o custo dos dois pares lock/unlock de g_hle_mu (mais
 * o g_susp_mu) em cada uma das ~350 mil chamadas D3D9 por segundo. Furar a fila
 * continua possível, como antes (quem pegava o mutex primeiro levava). Sem perder
 * sinal: quem espera conta-se em g_hle_waiting (seq_cst) antes de reler g_hle_held;
 * quem solta zera g_hle_held (seq_cst) antes de ler g_hle_waiting, e sinaliza sob o
 * mutex, que quem espera só larga dentro do cond_wait. */
static int hle_try(void)
{
    int z = 0;
    return __atomic_compare_exchange_n(&g_hle_held, &z, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

/* Giro antes de dormir (2026-11-07): as posses do lock do HLE são de microssegundos, e dormir
 * na variável de condição custa mais que isso para acordar. RE5_PROFILE no re5vk (04/11): a thread
 * de render passava 9,5% esperando o lock, 6% com ele já livre ("passando a vez": a latência de
 * acordar). RE5_HLE_SPIN=<n> muda o giro (0 = dorme direto, como antes). Com um núcleo só não
 * gira (quem tem o lock não roda enquanto giramos). */
static long re5_host_cpu_count(void)
{
#if defined(RE5_HOST_WINDOWS)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (long)si.dwNumberOfProcessors;
#else
    return sysconf(_SC_NPROCESSORS_ONLN);
#endif
}

static uint32_t hle_spin(void)
{
    static int64_t spin = -1;
    if (spin < 0) {
        const char *e = getenv("RE5_HLE_SPIN");
        int64_t v = e && *e ? (int64_t)strtoul(e, NULL, 10) : 2000;
        if (re5_host_cpu_count() < 2) v = 0;
        spin = v;
    }
    return (uint32_t)spin;
}

static inline void hle_pause(void)
{
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

static void hle_take(void)
{
    if (hle_try()) return;
    for (uint32_t i = 0, n = hle_spin(); i < n; i++) {
        hle_pause();
        if (!__atomic_load_n(&g_hle_held, __ATOMIC_RELAXED) && hle_try()) return;
    }
    re5_mutex_lock(&g_hle_mu);
    __atomic_add_fetch(&g_hle_waiting, 1, __ATOMIC_SEQ_CST);
    while (!hle_try()) {
        if (!t_pump_get()) {
            re5_cond_wait_ms(&g_hle_cv, &g_hle_mu, 0xFFFFFFFFu);
        } else if (re5_cond_wait_ms(&g_hle_cv, &g_hle_mu, 10) && __atomic_load_n(&g_hle_held, __ATOMIC_SEQ_CST)) {
            re5_mutex_unlock(&g_hle_mu);   /* o bombeamento roda sem o mutex */
            t_pump_get()();
            re5_mutex_lock(&g_hle_mu);
        }
    }
    __atomic_sub_fetch(&g_hle_waiting, 1, __ATOMIC_SEQ_CST);
    re5_mutex_unlock(&g_hle_mu);
}

static void hle_give(void)
{
    __atomic_store_n(&g_hle_held, 0, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&g_hle_waiting, __ATOMIC_SEQ_CST)) {
        re5_mutex_lock(&g_hle_mu);
        re5_cond_signal(&g_hle_cv);
        re5_mutex_unlock(&g_hle_mu);
    }
}

#if defined(RE5_HOST_WINDOWS)
static uint64_t now_ns(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (uint64_t)((double)t.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
#include <time.h>
static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#endif

uint64_t re5_stat_now_ns(void) { return now_ns(); }

static RE5_NOINLINE int *anon_depth_new(void)
{
    int *p = calloc(1, sizeof *p);
    if (!p) re5_fatal("thread", "sem memória");
    t_anon_depth_set(p);
    return p;
}

static int *depth_of(re5_thread *t)
{
    if (t) return &t->lock_depth;
    int *p = t_anon_depth_get();
    return p ? p : anon_depth_new();
}

static void take_turn(void)
{
    re5_mutex_lock(&g_lk);
    uint64_t my = g_next_ticket++;
    g_waiting++;
    while (g_serving != my) {
        if (!t_pump_get()) {
            re5_cond_wait_ms(&g_lk_cv, &g_lk, 0xFFFFFFFFu);
            continue;
        }
        re5_cond_wait_ms(&g_lk_cv, &g_lk, 10);
        if (g_serving == my) break;
        re5_mutex_unlock(&g_lk);   /* a fila não espera o bombeamento */
        t_pump_get()();
        re5_mutex_lock(&g_lk);
    }
    g_waiting--;
    g_turn_ns = now_ns();
    re5_mutex_unlock(&g_lk);
}

static void give_turn(void)
{
    re5_mutex_lock(&g_lk);
    g_serving++;
    re5_cond_broadcast(&g_lk_cv);
    re5_mutex_unlock(&g_lk);
}

void re5_guest_lock(void) { re5_guest_lock_as(t_self_get()); }

/* t = re5_thread_current() (ou NULL numa thread do host sem re5_thread): o thunk já a tem e
 * evita mais duas leituras de TLS em cada uma das ~1 milhão de chamadas D3D9 por segundo. */
void re5_guest_lock_as(re5_thread *t)
{
    ensure_init();
    int *depth = depth_of(t);
    if (*depth > 0) {   /* reentrante: guest -> host -> guest */
        (*depth)++;
        return;
    }
    int hle = re5_guest_lock_mode_hle();
    uint64_t wait0 = re5_stats_on ? now_ns() : 0;
    if (t) t->lock_wait = 1;
    for (;;) {
        if (t) wait_resumed(t);
        if (hle) hle_take();
        else take_turn();
        /* Ponto de suspensão: suspensa enquanto esperava (quem suspendeu tinha o
         * lock), passa a vez adiante e espera o ResumeThread. */
        if (!t || t->suspend == 0) break;
        if (hle) hle_give();
        else give_turn();
    }
    if (t) t->lock_wait = 0;
    if (wait0) RE5_STAT_ADD(RE5_ST_LOCKWAIT_NS, now_ns() - wait0);
    *depth = 1;
    g_holder = t;
}

/* RE5_THREAD_PRIO=1 (fase P7): SetThreadPriority do guest vale na thread do host, para a de
 * render/principal passar à frente dos workers. Só Windows; nos outros hosts não faz nada. */
void re5_thread_apply_priority(uint32_t tid, int prio)
{
#if defined(RE5_HOST_WINDOWS)
    static int on = -1;
    if (on < 0) on = getenv("RE5_THREAD_PRIO") && *getenv("RE5_THREAD_PRIO") && *getenv("RE5_THREAD_PRIO") != '0';
    if (!on) return;
    if (prio < THREAD_PRIORITY_LOWEST && prio != THREAD_PRIORITY_IDLE) prio = THREAD_PRIORITY_LOWEST;
    if (prio > THREAD_PRIORITY_HIGHEST && prio != THREAD_PRIORITY_TIME_CRITICAL) prio = THREAD_PRIORITY_HIGHEST;
    if (prio == THREAD_PRIORITY_TIME_CRITICAL) prio = THREAD_PRIORITY_HIGHEST;   /* nunca pior que a UI do host */
    re5_mutex_lock(&g_tid_mu);
    for (int i = 0; i < MAX_THREADS; i++) {
        re5_thread *t = g_threads[i];
        if (t && t->tid == tid && t->host) {
            SetThreadPriority((HANDLE)t->host, prio);
            break;
        }
    }
    re5_mutex_unlock(&g_tid_mu);
#else
    (void)tid;
    (void)prio;
#endif
}

#if defined(RE5_HOST_WINDOWS)
#include <tlhelp32.h>
typedef LONG (NTAPI *nt_query_thread_fn)(HANDLE, int, PVOID, ULONG, PULONG);
typedef HRESULT (WINAPI *get_thread_desc_fn)(HANDLE, PWSTR *);

static uint64_t ft_100ns(FILETIME f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }

/* RE5_FPS_LOG: no ExitProcess, o tempo de CPU de TODAS as threads do processo (inclusive as da
 * DXVK e do driver, que o RE5_PROFILE não amostra), por módulo da função inicial da thread. */
void re5_log_process_cpu(void)
{
    if (!re5_stats_on) return;
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    nt_query_thread_fn query = nt ? (nt_query_thread_fn)(void *)GetProcAddress(nt, "NtQueryInformationThread") : NULL;
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    get_thread_desc_fn desc = k32 ? (get_thread_desc_fn)(void *)GetProcAddress(k32, "GetThreadDescription") : NULL;
    FILETIME cr, ex, kn, us;
    if (!GetProcessTimes(GetCurrentProcess(), &cr, &ex, &kn, &us)) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    double wall = (double)(ft_100ns(now) - ft_100ns(cr)) / 1e7;
    double total = (double)(ft_100ns(kn) + ft_100ns(us)) / 1e7;
    RE5_INFO("cpu", "processo: %.1f s de parede, %.1f s de CPU em todas as threads (%.2f núcleos em média)", wall, total,
             wall > 0 ? total / wall : 0.0);
    static uint32_t prev_tid[256];
    static double prev_sec[256], prev_wall_t;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    struct row { double sec; char mod[40]; char name[48]; DWORD tid; } rows[256];
    struct { char mod[40]; double sec; } mods[16];
    int nr = 0, nm = 0;
    THREADENTRY32 te = {sizeof te};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId() || nr >= 256) continue;
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION | THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
        if (!h) continue;
        FILETIME tc, te2, tk, tu;
        if (GetThreadTimes(h, &tc, &te2, &tk, &tu)) {
            struct row *r = &rows[nr++];
            r->sec = (double)(ft_100ns(tk) + ft_100ns(tu)) / 1e7;
            r->tid = te.th32ThreadID;
            snprintf(r->mod, sizeof r->mod, "?");
            r->name[0] = 0;
            PVOID start = NULL;
            if (query && query(h, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof start, NULL) == 0 && start) {
                HMODULE m = NULL;
                if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       (LPCSTR)start, &m) && m) {
                    char path[MAX_PATH] = "?";
                    GetModuleFileNameA(m, path, sizeof path);
                    const char *b = strrchr(path, '\\');
                    snprintf(r->mod, sizeof r->mod, "%s", b ? b + 1 : path);
                }
            }
            PWSTR w = NULL;
            if (desc && SUCCEEDED(desc(h, &w)) && w) {
                WideCharToMultiByte(CP_UTF8, 0, w, -1, r->name, sizeof r->name, NULL, NULL);
                LocalFree(w);
            }
            int k = 0;
            while (k < nm && strcmp(mods[k].mod, r->mod)) k++;
            if (k == nm && nm < 16) { snprintf(mods[nm].mod, sizeof mods[nm].mod, "%s", r->mod); mods[nm++].sec = 0; }
            if (k < nm) mods[k].sec += r->sec;
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    for (int i = 0; i < nm; i++)
        RE5_INFO("cpu", "por módulo da thread: %-28s %7.1f s  (%4.1f%% da CPU do processo)", mods[i].mod, mods[i].sec,
                 total > 0 ? 100.0 * mods[i].sec / total : 0.0);
    /* Uso no intervalo desde a chamada anterior (% de um núcleo): quem está saturado e quem espera. */
    double dt = wall - prev_wall_t;
    for (int k = 0; k < 16; k++) {
        int bi = -1;
        for (int i = 0; i < nr; i++) if (rows[i].sec > 0 && (bi < 0 || rows[i].sec > rows[bi].sec)) bi = i;
        if (bi < 0 || rows[bi].sec < 0.05) break;
        double before = 0;
        for (int j = 0; j < 256; j++) if (prev_tid[j] == rows[bi].tid) before = prev_sec[j];
        double util = dt > 0.5 ? 100.0 * (rows[bi].sec - before) / dt : -1.0;
        if (util < 0)
            RE5_INFO("cpu", "  thread %5lu  %7.1f s total  %-24s %s", (unsigned long)rows[bi].tid, rows[bi].sec, rows[bi].mod,
                     rows[bi].name);
        else
            RE5_INFO("cpu", "  thread %5lu  %7.1f s total, %5.1f%% de um núcleo agora  %-24s %s", (unsigned long)rows[bi].tid,
                     rows[bi].sec, util, rows[bi].mod, rows[bi].name);
        rows[bi].sec = -rows[bi].sec;   /* marca como impressa; salvo abaixo */
    }
    for (int i = 0; i < nr && i < 256; i++) { prev_tid[i] = rows[i].tid; prev_sec[i] = rows[i].sec < 0 ? -rows[i].sec : rows[i].sec; }
    prev_wall_t = wall;
}
#elif defined(__linux__)
/* Lê utime+stime (em ticks) e o núcleo da última execução de /proc/self/task/<tid>/stat. */
static int proc_task_stat(int tid, char *name, size_t name_sz, double *sec, int *cpu)
{
    char path[64], buf[1024];
    snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char *lp = strchr(buf, '('), *rp = strrchr(buf, ')');
    if (!lp || !rp || rp < lp) return -1;
    size_t len = (size_t)(rp - lp - 1) < name_sz - 1 ? (size_t)(rp - lp - 1) : name_sz - 1;
    memcpy(name, lp + 1, len);
    name[len] = 0;
    /* Depois do ")": campo 3 (estado) em diante; utime = 14, stime = 15, processor = 39. */
    unsigned long long ut = 0, st = 0;
    int field = 3, proc = -1;
    for (char *p = rp + 2, *tok; (tok = strsep(&p, " ")) && field <= 39; field++) {
        if (field == 14) ut = strtoull(tok, NULL, 10);
        else if (field == 15) st = strtoull(tok, NULL, 10);
        else if (field == 39) proc = atoi(tok);
    }
    static long hz;
    if (!hz) hz = sysconf(_SC_CLK_TCK) > 0 ? sysconf(_SC_CLK_TCK) : 100;
    *sec = (double)(ut + st) / (double)hz;
    *cpu = proc;
    return 0;
}

/* Grupo da thread: "jogo" (thread do guest, pelo gettid), "dxvk" (dxvk-*), "driver" (mali-*,
 * kgsl-*, adreno: as threads que o driver Vulkan nomeia) e o nome dela no resto. */
static const char *task_group(int tid, const char *name, const int *guest, int ng)
{
    for (int i = 0; i < ng; i++) if (guest[i] == tid) return "jogo";
    if (!strncmp(name, "dxvk-", 5)) return "dxvk";
    if (!strncmp(name, "mali-", 5) || !strncmp(name, "kgsl", 4) || strstr(name, "dreno") || !strncmp(name, "GPU", 3))
        return "driver";
    return name;
}

/* RE5_FPS_LOG no Linux/Android: o mesmo relatório do Windows, de /proc/self/task. As threads
 * da DXVK native se nomeiam dxvk-* (android/dxvk/prepare.py liga o setThreadName). */
void re5_log_process_cpu(void)
{
    if (!re5_stats_on) return;
    enum { MAXR = 256, MAXG = 16 };
    static double t_first;
    static int prev_tid[MAXR];
    static double prev_sec[MAXR], prev_wall_t;
    double now = (double)now_ns() / 1e9;
    if (!t_first) t_first = now;
    double wall = now - t_first;   /* desde o primeiro relatório (o fps_log chama a cada 30 s) */
    int guest[MAX_THREADS], ng = 0;
    re5_mutex_lock(&g_tid_mu);
    for (int i = 0; i < MAX_THREADS; i++) if (g_threads[i] && g_threads[i]->host_tid) guest[ng++] = g_threads[i]->host_tid;
    re5_mutex_unlock(&g_tid_mu);
    struct row { double sec, util; char name[32]; const char *grp; int tid, cpu; } rows[MAXR];
    struct { char grp[32]; double util; } grps[MAXG];
    int nr = 0, nm = 0;
    double dt = wall - prev_wall_t, total_util = 0;
    DIR *d = opendir("/proc/self/task");
    if (!d) return;
    for (struct dirent *e; (e = readdir(d)) && nr < MAXR;) {
        int tid = atoi(e->d_name);
        if (tid <= 0) continue;
        struct row *r = &rows[nr];
        if (proc_task_stat(tid, r->name, sizeof r->name, &r->sec, &r->cpu)) continue;
        r->tid = tid;
        r->grp = task_group(tid, r->name, guest, ng);
        double before = -1;
        for (int j = 0; j < MAXR; j++) if (prev_tid[j] == tid) before = prev_sec[j];
        r->util = dt > 0.5 && before >= 0 ? 100.0 * (r->sec - before) / dt : -1.0;
        if (r->util >= 0) {
            total_util += r->util;
            int k = 0;
            while (k < nm && strcmp(grps[k].grp, r->grp)) k++;
            if (k == nm && nm < MAXG) { snprintf(grps[nm].grp, sizeof grps[nm].grp, "%s", r->grp); grps[nm++].util = 0; }
            if (k < nm) grps[k].util += r->util;
        }
        nr++;
    }
    closedir(d);
    if (dt > 0.5) {
        RE5_INFO("cpu", "últimos %.0f s: %.2f núcleos em todas as threads", dt, total_util / 100.0);
        for (int i = 0; i < nm; i++)
            RE5_INFO("cpu", "por grupo da thread: %-16s %6.1f%% de um núcleo  (%4.1f%% da CPU do processo)", grps[i].grp,
                     grps[i].util, total_util > 0 ? 100.0 * grps[i].util / total_util : 0.0);
    }
    for (int k = 0; k < 16; k++) {
        int bi = -1;
        for (int i = 0; i < nr; i++)
            if (rows[i].sec > 0 && (bi < 0 || rows[i].util > rows[bi].util ||
                                    (rows[i].util == rows[bi].util && rows[i].sec > rows[bi].sec)))
                bi = i;
        if (bi < 0 || rows[bi].sec < 0.05) break;
        struct row *r = &rows[bi];
        if (r->util < 0)
            RE5_INFO("cpu", "  thread %5d  %7.1f s total  %-6s %s", r->tid, r->sec, r->grp, r->name);
        else
            RE5_INFO("cpu", "  thread %5d  %7.1f s total, %5.1f%% de um núcleo agora (cpu%d)  %-6s %s", r->tid, r->sec,
                     r->util, r->cpu, r->grp, r->name);
        r->sec = -r->sec;   /* marca como impressa; salvo abaixo */
    }
    for (int i = 0; i < MAXR; i++) {
        prev_tid[i] = i < nr ? rows[i].tid : 0;
        prev_sec[i] = i < nr ? (rows[i].sec < 0 ? -rows[i].sec : rows[i].sec) : 0;
    }
    prev_wall_t = wall;
}
#else
void re5_log_process_cpu(void) {}
#endif

void re5_thread_set_lock_wait_pump(void (*fn)(void)) { t_pump_set(fn); }
int re5_thread_has_pump(void) { return t_pump_get() != NULL; }
void re5_thread_pump(void)
{
    if (t_pump_get()) t_pump_get()();
}

void re5_guest_preempt(void)
{
    re5_thread *t = t_self_get();
    if (g_mode == 1) {   /* hle: nada a ceder; só o ponto de suspensão do código do guest */
        if (t && t->suspend > 0 && t->lock_depth == 0) wait_resumed(t);
        return;
    }
    if (!g_waiting || !t || t->lock_depth != 1 || t->thunk) return;
    if (now_ns() - g_turn_ns < QUANTUM_NS) return;
    re5_guest_unlock();
    re5_guest_lock();
}

uint32_t re5_thread_suspend(re5_thread *t)
{
    ensure_init();
    re5_mutex_lock(&g_susp_mu);
    uint32_t prev = (uint32_t)t->suspend++;
    re5_mutex_unlock(&g_susp_mu);
    if (t == t_self_get()) {   /* a própria thread: para já, sem o lock */
        int depth = re5_guest_lock_release_all();
        wait_resumed(t);
        re5_guest_lock_reacquire(depth);
    }
    return prev;
}

uint32_t re5_thread_resume(re5_thread *t)
{
    ensure_init();
    re5_mutex_lock(&g_susp_mu);
    uint32_t prev = (uint32_t)t->suspend;
    if (t->suspend > 0 && --t->suspend == 0) re5_cond_broadcast(&g_susp_cv);
    re5_mutex_unlock(&g_susp_mu);
    return prev;
}

void re5_guest_unlock(void) { re5_guest_unlock_as(t_self_get()); }

void re5_guest_unlock_as(re5_thread *t)
{
    int *depth = depth_of(t);
    if (*depth <= 0) re5_fatal("thread", "re5_guest_unlock sem o lock do guest");
    if (--*depth == 0) {
        g_holder = NULL;
        if (g_mode == 1) hle_give();
        else give_turn();
    }
}

int re5_guest_lock_release_all(void)
{
    int depth = t_self_get() ? t_self_get()->lock_depth : 0;
    for (int i = 0; i < depth; i++) re5_guest_unlock();
    return depth;
}

void re5_thread_yield(void) { re5_host_yield(); }

void re5_guest_lock_reacquire(int depth)
{
    for (int i = 0; i < depth; i++) re5_guest_lock();
}

/* ---- watchdog (RE5_WATCHDOG=<segundos>) ---- */

static void watchdog_main(void *arg)
{
    uint32_t secs = (uint32_t)(uintptr_t)arg;
    uint32_t last_tid[MAX_THREADS] = {0}, last_pos[MAX_THREADS] = {0};
    for (;;) {
        re5_host_sleep_ms(secs * 1000u);
        re5_mutex_lock(&g_tid_mu);
        for (int i = 0; i < MAX_THREADS; i++) {
            re5_thread *t = g_threads[i];
            if (!t) continue;
            uint32_t pos = *t->trail_pos;
            uint32_t delta = last_tid[i] == t->tid ? pos - last_pos[i] : pos;
            last_tid[i] = t->tid;
            last_pos[i] = pos;
            const char *th = t->thunk;
            /* Os últimos destinos da trilha (thunks pelo nome): numa thread que gira, mostram o laço. */
            char tail[256];
            size_t k = 0;
            tail[0] = 0;
            for (uint32_t j = 0; j < 8 && j < pos && j < RE5_TRAIL && k < sizeof tail - 48; j++) {
                uint32_t va = t->trail[(pos - 1 - j) % RE5_TRAIL];
                const re5_thunk *tk = re5_thunk_get(va);
                const char *nm = tk ? tk->name : re5_name_lookup(va);
                if (nm) k += (size_t)snprintf(tail + k, sizeof tail - k, " %.40s", nm);
                else k += (size_t)snprintf(tail + k, sizeof tail - k, " 0x%08X", va);
            }
            RE5_INFO("watchdog", "tid 0x%X: %s, +%u dispatches, %s%s; trilha:%s", t->tid,
                     t->lock_wait ? "esperando o lock" : t->lock_depth > 0 ? "com o lock" : "sem o lock", delta,
                     th ? "no host: " : "no guest", th ? th : "", tail);
        }
        re5_mutex_unlock(&g_tid_mu);
    }
}

void re5_watchdog_start(void)
{
    const char *e = getenv("RE5_WATCHDOG");
    long secs = e ? strtol(e, NULL, 10) : 0;
    if (secs <= 0) return;
    ensure_init();
    if (re5_host_thread_start(watchdog_main, (void *)(uintptr_t)secs, 1u << 20) != 0)
        RE5_WARN("watchdog", "não consegui criar a thread do watchdog");
    else
        RE5_INFO("watchdog", "relatório das threads do guest a cada %ld s", secs);
}

/* ---- perfil por amostragem (RE5_PROFILE=<segundos>) ---- */

#if defined(RE5_HOST_WINDOWS)
/* host..end: corpo da função no re5.exe. `end` vem da .pdata (RtlLookupFunctionEntry): sem ela, uma
 * amostra em código que fica depois da última função gerada de uma seção (overrides.c, SDL2, FFmpeg,
 * CRT entre .text e .text$h*) caía na função de endereço logo abaixo (o "balde" 0x00F492A0). */
typedef struct { uintptr_t host, end; uint32_t va; } prof_fn;
static prof_fn *g_pf;          /* funções geradas por endereço do host */
static uint32_t g_npf, *g_pf_hits;
#define PROF_THUNKS 512
static const char *g_pt_name[PROF_THUNKS];
static uint32_t g_pt_hits[PROF_THUNKS];
/* Amostras de espera pelo lock: em que thunk a thread quer entrar, e o que a
 * dona do lock está rodando naquele instante (handler, ou "código do guest"
 * num guest_call de dentro de handler). */
static const char *g_pw_name[PROF_THUNKS], *g_ph_name[PROF_THUNKS];
static uint32_t g_pw_hits[PROF_THUNKS], g_ph_hits[PROF_THUNKS];
/* Parada num handler sem lock (espera de evento, Sleep, seção crítica...): em qual. O tempo
 * fora do "rodando" de uma thread mora aqui; sem esta tabela ele sumia do relatório. */
static const char *g_pi_name[PROF_THUNKS];
static uint32_t g_pi_hits[PROF_THUNKS];
static uint64_t g_pi_total;
/* Diagnóstico de seções críticas disputadas amostradas pelo perfil */
#define PROF_CS 128
typedef struct {
    uint32_t cs;
    uint32_t owner;
    uint32_t hits;
} prof_cs_slot;
static prof_cs_slot g_pcs[PROF_CS];
static uint64_t g_pcs_total;

/* Por thread (índice em g_threads), em ticks: rodando no código gerado / num handler / no
 * runtime e outros, parada sem o lock, esperando o lock. Com o TID para o relatório saber de
 * quem era a vaga (a thread pode ter saído e a vaga voltado a ser usada). */
enum { PT_GEN, PT_HOST, PT_OTHER, PT_STOPPED, PT_LOCKW, PT_N };
typedef struct { uint32_t tid, start_va; int is_main; uint32_t n[PT_N]; } prof_thr;
static prof_thr g_pthr[MAX_THREADS];

/* Esperas em WaitFor* amostradas: quem espera, qual handle (o 1º, e quantos) e quem deu o último
 * sinal nele (re5_thread.wait_*, gravados pela própria thread em kernel32_sync.c). */
#define PROF_WAIT 128
typedef struct { uint32_t waiter, h, n, sig, hits; } prof_wait;
static prof_wait g_pwt[PROF_WAIT];

static void wait_hit(uint32_t waiter, uint32_t h, uint32_t n, uint32_t sig)
{
    uint32_t k = (waiter * 31u + (h >> 2)) % PROF_WAIT;
    for (uint32_t i = 0; i < PROF_WAIT; i++, k = (k + 1) % PROF_WAIT) {
        if ((g_pwt[k].waiter == waiter && g_pwt[k].h == h) || !g_pwt[k].hits) {
            g_pwt[k].waiter = waiter;
            g_pwt[k].h = h;
            g_pwt[k].n = n;
            if (sig) g_pwt[k].sig = sig;
            g_pwt[k].hits++;
            return;
        }
    }
}

/* Sob g_tid_mu (o laço do perfil): mais uma amostra da categoria `k` para a thread da vaga `i`. */
static void prof_thr_hit(int i, const re5_thread *t, int k)
{
    prof_thr *p = &g_pthr[i];
    if (p->tid != t->tid) {
        memset(p, 0, sizeof *p);
        p->tid = t->tid;
        p->start_va = t->start_va;
        p->is_main = t->is_main;
    }
    p->n[k]++;
}

/* "re5-main", "g<função inicial>" (como o thread_cpu.py e o RE5_PROFILE_THREAD) ou o TID.
 * Procura nas threads vivas (pega g_tid_mu) e, se a thread já saiu, nas vagas amostradas. */
static void thr_label(uint32_t tid, char *buf, size_t n)
{
    if (!tid) { snprintf(buf, n, "ninguém ainda"); return; }
    uint32_t va = 0;
    int main_ = 0, found = 0;
    re5_mutex_lock(&g_tid_mu);
    for (int i = 0; i < MAX_THREADS && !found; i++)
        if (g_threads[i] && g_threads[i]->tid == tid) va = g_threads[i]->start_va, main_ = g_threads[i]->is_main, found = 1;
    re5_mutex_unlock(&g_tid_mu);
    for (int i = 0; i < MAX_THREADS && !found; i++)
        if (g_pthr[i].tid == tid) va = g_pthr[i].start_va, main_ = g_pthr[i].is_main, found = 1;
    if (found && main_) snprintf(buf, n, "re5-main");
    else if (found && va) snprintf(buf, n, "g%08X", va);
    else snprintf(buf, n, "tid 0x%X", tid);
}

static void thr_report(uint64_t ticks)
{
    if (!ticks) return;
    double d = (double)ticks / 100.0;
    RE5_INFO("profile", "  por thread (%% do tempo de parede de cada uma):");
    int done[MAX_THREADS] = {0};
    for (int k = 0; k < MAX_THREADS; k++) {
        int bi = -1;
        uint32_t best = 0;
        for (int i = 0; i < MAX_THREADS; i++) {
            const prof_thr *p = &g_pthr[i];
            uint32_t s = p->n[PT_GEN] + p->n[PT_HOST] + p->n[PT_OTHER] + p->n[PT_STOPPED] + p->n[PT_LOCKW];
            if (p->tid && !done[i] && s > best) best = s, bi = i;
        }
        if (bi < 0) break;
        done[bi] = 1;
        const prof_thr *p = &g_pthr[bi];
        char nm[32];
        thr_label(p->tid, nm, sizeof nm);
        RE5_INFO("profile", "    thread %-10s rodando %5.1f%% (gerado %5.1f%%, host %5.1f%%, outros %5.1f%%), parada %5.1f%%, "
                 "esperando o lock %4.1f%%", nm, (p->n[PT_GEN] + p->n[PT_HOST] + p->n[PT_OTHER]) / d, p->n[PT_GEN] / d,
                 p->n[PT_HOST] / d, p->n[PT_OTHER] / d, p->n[PT_STOPPED] / d, p->n[PT_LOCKW] / d);
    }
    RE5_INFO("profile", "  esperas em WaitFor* (%% do tempo de parede de quem espera):");
    for (int k = 0; k < 16; k++) {
        uint32_t best = 0, bi = 0;
        for (uint32_t i = 0; i < PROF_WAIT; i++)
            if (g_pwt[i].hits > best) best = g_pwt[i].hits, bi = i;
        if (!best) break;
        prof_wait *w = &g_pwt[bi];
        char a[32], b[32];
        thr_label(w->waiter, a, sizeof a);
        thr_label(w->sig, b, sizeof b);
        RE5_INFO("profile", "    %5.1f%%  %s espera handle 0x%X%s, último sinal por %s", 100.0 * best / (double)ticks, a,
                 w->h, w->n > 1 ? " (e mais, WaitForMultipleObjects)" : "", b);
        w->hits = 0;
    }
    memset(g_pwt, 0, sizeof g_pwt);
    memset(g_pthr, 0, sizeof g_pthr);
}

static void cs_hit(uint32_t cs, uint32_t owner)
{
    g_pcs_total++;
    uint32_t h = (cs >> 4) % PROF_CS;
    for (uint32_t i = 0; i < PROF_CS; i++, h = (h + 1) % PROF_CS) {
        if (g_pcs[h].cs == cs || !g_pcs[h].cs) {
            g_pcs[h].cs = cs;
            if (owner) g_pcs[h].owner = owner;
            g_pcs[h].hits++;
            return;
        }
    }
}
/* Fora do código gerado e fora de handler: RIP (em blocos de 16 bytes) para o nm. */
#define PROF_OTHER 4096
static uintptr_t g_po_rip[PROF_OTHER];
static uint32_t g_po_hits[PROF_OTHER];

/* RE5_PROFILE_RIPS=<arquivo>: cada endereço exato do host amostrado no código gerado, para o
 * scripts/prof_lines.py levar até a linha do C gerado e à instrução x86 de origem. */
#define PROF_RIPS 262144
static uintptr_t g_pr_rip[PROF_RIPS];
static uint32_t g_pr_hits[PROF_RIPS];

static void pr_hit(uintptr_t rip)
{
    uint32_t h = (uint32_t)((rip * 0x9E3779B97F4A7C15ull) >> 46) % PROF_RIPS;
    for (uint32_t i = 0; i < 256; i++, h = (h + 1) % PROF_RIPS) {
        if (g_pr_rip[h] == rip || !g_pr_rip[h]) {
            g_pr_rip[h] = rip;
            g_pr_hits[h]++;
            return;
        }
    }
}

static void pr_dump(void)
{
    const char *path = getenv("RE5_PROFILE_RIPS");
    if (!path || !*path) return;
    FILE *f = fopen(path, "a");
    if (!f) return;
    uintptr_t mod = (uintptr_t)GetModuleHandleA(NULL);
    for (uint32_t i = 0; i < PROF_RIPS; i++)
        if (g_pr_hits[i] && g_pr_rip[i] >= mod)
            fprintf(f, "0x%llx %u\n", (unsigned long long)(g_pr_rip[i] - mod + 0x140000000ull), g_pr_hits[i]);
    fclose(f);
    memset(g_pr_rip, 0, sizeof g_pr_rip);
    memset(g_pr_hits, 0, sizeof g_pr_hits);
}

/* RE5_PROFILE_HRIPS=<arquivo>: o mesmo para as amostras DENTRO de handlers do host (D3D9/vk2, kernel32...):
 * o perfil só dizia em qual thunk a thread estava; aqui sai o endereço exato do host para o addr2line. */
static uintptr_t g_hr_rip[PROF_RIPS];
static uint32_t g_hr_hits[PROF_RIPS];

static void hr_hit(uintptr_t rip)
{
    uint32_t h = (uint32_t)((rip * 0x9E3779B97F4A7C15ull) >> 46) % PROF_RIPS;
    for (uint32_t i = 0; i < 256; i++, h = (h + 1) % PROF_RIPS) {
        if (g_hr_rip[h] == rip || !g_hr_rip[h]) {
            g_hr_rip[h] = rip;
            g_hr_hits[h]++;
            return;
        }
    }
}

static void hr_dump(void)
{
    const char *path = getenv("RE5_PROFILE_HRIPS");
    if (!path || !*path) return;
    FILE *f = fopen(path, "a");
    if (!f) return;
    uintptr_t mod = (uintptr_t)GetModuleHandleA(NULL);
    for (uint32_t i = 0; i < PROF_RIPS; i++)
        if (g_hr_hits[i] && g_hr_rip[i] >= mod && g_hr_rip[i] < mod + 0x10000000u)
            fprintf(f, "0x%llx %u\n", (unsigned long long)(g_hr_rip[i] - mod + 0x140000000ull), g_hr_hits[i]);
    fclose(f);
    memset(g_hr_rip, 0, sizeof g_hr_rip);
    memset(g_hr_hits, 0, sizeof g_hr_hits);
}

static void po_hit(uintptr_t rip)
{
    rip &= ~(uintptr_t)15;
    uint32_t h = (uint32_t)(rip >> 4) % PROF_OTHER;
    for (uint32_t i = 0; i < 64; i++, h = (h + 1) % PROF_OTHER) {
        if (g_po_rip[h] == rip || !g_po_rip[h]) {
            g_po_rip[h] = rip;
            g_po_hits[h]++;
            return;
        }
    }
}

static int pf_cmp(const void *a, const void *b)
{
    uintptr_t x = ((const prof_fn *)a)->host, y = ((const prof_fn *)b)->host;
    return x < y ? -1 : x > y;
}

/* Função gerada cujo corpo [host, end) contém `rip`, ou -1. */
static int pf_find(uintptr_t rip)
{
    if (!g_npf || rip < g_pf[0].host) return -1;
    uint32_t lo = 0, hi = g_npf;
    while (hi - lo > 1) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (g_pf[mid].host <= rip) lo = mid; else hi = mid;
    }
    return rip < g_pf[lo].end ? (int)lo : -1;
}

/* Fim do corpo da função que começa em `host`, pela .pdata; sem entrada (folha sem unwind), o início da
 * próxima função da tabela (`next`, 0 se não há), limitado a 64 KiB. */
static uintptr_t pf_end(uintptr_t host, uintptr_t next)
{
    DWORD64 base = 0;
    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry((DWORD64)host, &base, NULL);
    if (rf && base + rf->BeginAddress == host) return (uintptr_t)(base + rf->EndAddress);
    uintptr_t lim = host + 0x10000u;
    return next && next < lim ? next : lim;
}

static void tab_hit(const char **names, uint32_t *hits, const char *name)
{
    uint32_t h = (uint32_t)((uintptr_t)name >> 3) % PROF_THUNKS;
    for (uint32_t i = 0; i < PROF_THUNKS; i++, h = (h + 1) % PROF_THUNKS) {
        if (names[h] == name || !names[h]) {
            names[h] = name;
            hits[h]++;
            return;
        }
    }
}

static void pt_hit(const char *name) { tab_hit(g_pt_name, g_pt_hits, name); }

static void tab_report(const char *title, const char **names, uint32_t *hits, uint64_t total, int n)
{
    for (int k = 0; k < n; k++) {
        uint32_t best = 0, bi = 0;
        for (uint32_t i = 0; i < PROF_THUNKS; i++)
            if (hits[i] > best) best = hits[i], bi = i;
        if (!best) break;
        RE5_INFO("profile", "  %5.1f%%  %s %s", 100.0 * best / (double)total, title, names[bi]);
        hits[bi] = 0;
    }
    memset(hits, 0, PROF_THUNKS * sizeof *hits);
    memset((void *)names, 0, PROF_THUNKS * sizeof *names);
}

static void prof_report(uint64_t total, uint64_t gen, uint64_t host, uint64_t other, uint64_t lockw, uint64_t busy,
                        uint64_t ticks)
{
    if (!total) return;
    RE5_INFO("profile", "%llu amostras em %llu ticks: alguma thread rodando em %.1f%% dos ticks",
             (unsigned long long)total, (unsigned long long)ticks, ticks ? 100.0 * (double)busy / (double)ticks : 0.0);
    RE5_INFO("profile", "  código gerado %.1f%%, handlers do host %.1f%%, runtime/outros %.1f%%, esperando o lock %.1f%%",
             100.0 * (double)gen / (double)total, 100.0 * (double)host / (double)total,
             100.0 * (double)other / (double)total, 100.0 * (double)lockw / (double)total);
    for (int k = 0; k < 25; k++) {   /* as 25 funções do guest mais amostradas */
        uint32_t best = 0, bi = 0;
        for (uint32_t i = 0; i < g_npf; i++)
            if (g_pf_hits[i] > best) best = g_pf_hits[i], bi = i;
        if (!best) break;
        const char *nm = re5_name_lookup(g_pf[bi].va);
        RE5_INFO("profile", "  %5.1f%%  0x%08X%s%s", 100.0 * best / (double)total, g_pf[bi].va,
                 nm ? "  " : "", nm ? nm : "");
        g_pf_hits[bi] = 0;
    }
    for (int k = 0; k < 12; k++) {
        uint32_t best = 0, bi = 0;
        for (uint32_t i = 0; i < PROF_THUNKS; i++)
            if (g_pt_hits[i] > best) best = g_pt_hits[i], bi = i;
        if (!best) break;
        RE5_INFO("profile", "  %5.1f%%  %s", 100.0 * best / (double)total, g_pt_name[bi]);
        g_pt_hits[bi] = 0;
    }
    /* Endereços como no `nm re5.exe` (base preferida 0x140000000, sem o ASLR). */
    uintptr_t mod = (uintptr_t)GetModuleHandleA(NULL);
    for (int k = 0; k < 12; k++) {
        uint32_t best = 0, bi = 0;
        for (uint32_t i = 0; i < PROF_OTHER; i++)
            if (g_po_hits[i] > best) best = g_po_hits[i], bi = i;
        if (!best) break;
        uintptr_t r = g_po_rip[bi];
        if (r >= mod && r - mod < 0x40000000u)
            RE5_INFO("profile", "  %5.1f%%  re5.exe 0x%llx", 100.0 * best / (double)total,
                     (unsigned long long)(r - mod + 0x140000000ull));
        else {
            HMODULE m = NULL;
            char name[MAX_PATH] = "?";
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCSTR)r, &m) && m) {
                GetModuleFileNameA(m, name, sizeof name);
                const char *b = strrchr(name, '\\');
                if (b) memmove(name, b + 1, strlen(b));
            }
            RE5_INFO("profile", "  %5.1f%%  fora do re5.exe: %s+0x%llx", 100.0 * best / (double)total, name,
                     (unsigned long long)(r - (uintptr_t)m));
        }
        g_po_hits[bi] = 0;
    }
    tab_report("esperando para entrar em", g_pw_name, g_pw_hits, total, 10);
    tab_report("enquanto o lock está com", g_ph_name, g_ph_hits, total, 10);
    /* Em % das amostras "paradas" (não entram no total acima): onde a thread espera. */
    if (g_pi_total) {
        RE5_INFO("profile", "  parada em handler sem lock: %llu amostras (%.1f%% do que rodou)",
                 (unsigned long long)g_pi_total, 100.0 * (double)g_pi_total / (double)total);
        tab_report("parada em", g_pi_name, g_pi_hits, g_pi_total, 10);
        g_pi_total = 0;
    }
    if (g_pcs_total) {
        RE5_INFO("profile", "  seções críticas (CS) mais disputadas (%llu amostras em espera):",
                 (unsigned long long)g_pcs_total);
        for (int k = 0; k < 8; k++) {
            uint32_t best = 0, bi = 0;
            for (uint32_t i = 0; i < PROF_CS; i++) {
                if (g_pcs[i].hits > best) {
                    best = g_pcs[i].hits;
                    bi = i;
                }
            }
            if (!best) break;
            uint32_t cs = g_pcs[bi].cs;
            uint32_t owner = g_pcs[bi].owner;
            const re5_thread *oth = NULL;
            for (int i = 0; i < MAX_THREADS; i++) {
                if (g_threads[i] && g_threads[i]->tid == owner) {
                    oth = g_threads[i];
                    break;
                }
            }
            char oname[32];
            if (!owner) snprintf(oname, sizeof oname, "livre/passando");
            else if (oth && oth->is_main) snprintf(oname, sizeof oname, "re5-main");
            else if (oth && oth->start_va) snprintf(oname, sizeof oname, "g%08X", oth->start_va);
            else snprintf(oname, sizeof oname, "tid 0x%X", owner);

            const char *cs_sym = re5_name_lookup(cs);
            const re5_image *img = re5_image_main();
            char loc[64] = "";
            if (img && cs >= img->base && cs < img->base + img->size) {
                snprintf(loc, sizeof loc, " (imagem+0x%X)", (unsigned)(cs - img->base));
            } else if (cs >= RE5_MEM_DYN_LO) {
                snprintf(loc, sizeof loc, " (heap)");
            }

            RE5_INFO("profile", "    %5.1f%%  CS 0x%08X%s (dona: %s)%s%s",
                     100.0 * best / (double)g_pcs_total, cs, loc, oname,
                     cs_sym ? "  " : "", cs_sym ? cs_sym : "");
            g_pcs[bi].hits = 0;
        }
        g_pcs_total = 0;
        memset(g_pcs, 0, sizeof g_pcs);
    }
    re5_k32_cs_contend_report();
    pr_dump();
    hr_dump();
    memset(g_po_rip, 0, sizeof g_po_rip);
    memset(g_po_hits, 0, sizeof g_po_hits);
    memset(g_pf_hits, 0, g_npf * sizeof *g_pf_hits);
    memset(g_pt_hits, 0, sizeof g_pt_hits);
    memset((void *)g_pt_name, 0, sizeof g_pt_name);
}

/* RE5_PROFILE_THREAD: amostra só as threads que casam. "main" = a principal do jogo (a que
 * segura o fps); um número hexadecimal = a função inicial da thread (o nome "gXXXXXXXX" que o
 * thread_cpu.py mostra) ou o TID do guest. Vazio = todas. */
static int g_pf_main_only;
static uint32_t g_pf_match;

static int prof_wanted(const re5_thread *t)
{
    if (g_pf_main_only) return t->is_main;
    if (g_pf_match) return t->start_va == g_pf_match || t->tid == g_pf_match;
    return 1;
}

static void profile_main(void *arg)
{
    uint32_t secs = (uint32_t)(uintptr_t)arg;
    re5_thread_set_host_name("re5-profile");
    uint64_t total = 0, gen = 0, host = 0, other = 0, lockw = 0, busy = 0, ticks = 0, running = 0;
    DWORD last = GetTickCount();
    uint32_t last_pc = 0;
    for (;;) {
        Sleep(1);
        ticks++;
        int any = 0;   /* threads rodando neste tick */
        re5_mutex_lock(&g_tid_mu);
        for (int i = 0; i < MAX_THREADS; i++) {
            re5_thread *t = g_threads[i];
            if (!t || !t->host || !prof_wanted(t)) continue;
            if (t->lock_wait) {   /* parada na fila do lock: custo da serialização */
                total++;
                lockw++;
                prof_thr_hit(i, t, PT_LOCKW);
                const char *want = t->thunk;
                re5_thread *h = g_holder;
                const char *has = h ? h->thunk : NULL;
                tab_hit(g_pw_name, g_pw_hits, want ? want : "(código do guest)");
                tab_hit(g_ph_name, g_ph_hits, has ? has : h ? "(código do guest)" : "(ninguém: passando a vez)");
                continue;
            }
            const char *th = t->thunk;
            /* Sem o lock dentro de um handler: bloqueada numa espera (ou um handler
             * NOLOCK curto), não conta. No modo global, sem o lock = parada. */
            if (t->lock_depth <= 0 && (th || g_mode != 1)) {
                prof_thr_hit(i, t, PT_STOPPED);
                if (th) {
                    g_pi_total++;
                    tab_hit(g_pi_name, g_pi_hits, th);
                    if (t->cs_waiting) cs_hit(t->cs_waiting, t->cs_owner);
                    uint32_t wh = t->wait_h;
                    if (wh) wait_hit(t->tid, wh, t->wait_n, t->wait_sig);
                }
                continue;
            }
            any++;
            CONTEXT ctx;
            memset(&ctx, 0, sizeof ctx);
            ctx.ContextFlags = CONTEXT_CONTROL;
            if (SuspendThread((HANDLE)t->host) == (DWORD)-1) continue;
            BOOL ok = GetThreadContext((HANDLE)t->host, &ctx);
            /* Relido com a thread parada: entre a 1ª leitura e o SuspendThread ela
             * pode ter entrado num handler sem lock (Sleep, esperas), e o RIP no
             * ntdll contava como "runtime/outros". */
            th = t->thunk;
            int idle = t->lock_depth <= 0 && th && g_mode == 1;
            ResumeThread((HANDLE)t->host);
            if (idle) {
                prof_thr_hit(i, t, PT_STOPPED);
                g_pi_total++;
                tab_hit(g_pi_name, g_pi_hits, th);
                if (t->cs_waiting) cs_hit(t->cs_waiting, t->cs_owner);
                uint32_t wh = t->wait_h;
                if (wh) wait_hit(t->tid, wh, t->wait_n, t->wait_sig);
            }
            if (!ok || idle) continue;
            total++;
            int f = pf_find((uintptr_t)ctx.Rip);
            if (th) {
                host++;
                pt_hit(th);
                hr_hit((uintptr_t)ctx.Rip);
                prof_thr_hit(i, t, PT_HOST);
            } else if (f >= 0) {
                gen++;
                g_pf_hits[f]++;
                pr_hit((uintptr_t)ctx.Rip);
                prof_thr_hit(i, t, PT_GEN);
            } else {
                other++;
                po_hit((uintptr_t)ctx.Rip);
                prof_thr_hit(i, t, PT_OTHER);
            }
        }
        re5_mutex_unlock(&g_tid_mu);
        busy += any > 0;
        running += (uint64_t)any;
        if (GetTickCount() - last >= secs * 1000u) {
            prof_report(total, gen, host, other, lockw, busy, ticks);
            uint32_t pc = re5_d3d9_present_count();
            if (ticks) RE5_INFO("profile", "  threads rodando (código do guest ou handler) por tick: %.2f; %.1f Present/s",
                                (double)running / (double)ticks, (double)(pc - last_pc) * 1000.0 / (double)(GetTickCount() - last));
            last_pc = pc;
            thr_report(ticks);
            {   /* chamadas diretas entre funções geradas (RE5_CALL/TAILCALL) por segundo, somadas nas threads */
                static uint64_t last_calls;
                uint64_t calls = 0;
                re5_mutex_lock(&g_tid_mu);
                for (int i = 0; i < MAX_THREADS; i++) if (g_threads[i]) calls += g_threads[i]->cpu.ncalls;
                re5_mutex_unlock(&g_tid_mu);
                RE5_INFO("profile", "  chamadas diretas entre funções geradas: %.2f milhões/s (+ as indiretas, que passam pelo dispatch)",
                         (double)(uint32_t)(calls - last_calls) / 1e3 / (double)(GetTickCount() - last));
                last_calls = calls;
            }
            total = gen = host = other = lockw = busy = ticks = running = 0;
            last = GetTickCount();
        }
    }
}
#endif

void re5_profile_start(void)
{
    const char *e = getenv("RE5_PROFILE");
    long secs = e ? strtol(e, NULL, 10) : 0;
    if (secs <= 0) return;
#if defined(RE5_HOST_WINDOWS)
    ensure_init();
    g_npf = re5_lifted_count;
    g_pf = calloc(g_npf ? g_npf : 1, sizeof *g_pf);
    g_pf_hits = calloc(g_npf ? g_npf : 1, sizeof *g_pf_hits);
    if (!g_pf || !g_pf_hits) re5_fatal("profile", "sem memória");
    for (uint32_t i = 0; i < g_npf; i++) g_pf[i] = (prof_fn){(uintptr_t)re5_lifted_table[i].fn, 0, re5_lifted_table[i].va};
    qsort(g_pf, g_npf, sizeof *g_pf, pf_cmp);
    for (uint32_t i = 0; i < g_npf; i++) g_pf[i].end = pf_end(g_pf[i].host, i + 1 < g_npf ? g_pf[i + 1].host : 0);
    const char *only = getenv("RE5_PROFILE_THREAD");
    if (only && *only) {
        if (!strcmp(only, "main")) g_pf_main_only = 1;
        else g_pf_match = (uint32_t)strtoul(only[0] == 'g' ? only + 1 : only, NULL, 16);
        RE5_INFO("profile", "só as threads que casam com RE5_PROFILE_THREAD=%s", only);
    }
    if (re5_host_thread_start(profile_main, (void *)(uintptr_t)secs, 1u << 20) != 0)
        RE5_WARN("profile", "não consegui criar a thread do perfil");
    else
        RE5_INFO("profile", "amostragem a cada 1 ms, relatório a cada %ld s (%u funções geradas)", secs, g_npf);
#else
    RE5_WARN("profile", "RE5_PROFILE só existe no Windows por enquanto");
#endif
}

/* ---- threads do host com pilha grande ---- */

typedef struct { void (*fn)(void *); void *arg; } trampoline;

#if defined(RE5_HOST_WINDOWS)
/* Num estouro da pilha do host o filtro do crash.c roda na própria pilha estourada:
 * sem reserva ele falha no __chkstk e o processo some sem log (visto no RE5,
 * 2026-10-24: 0xC0000005 em ntdll!__chkstk). */
static void stack_guarantee(void)
{
    ULONG g = 256u << 10;
    SetThreadStackGuarantee(&g);
}

static DWORD WINAPI host_entry(LPVOID p)
{
    trampoline *tr = p;
    stack_guarantee();
    tr->fn(tr->arg);
    return 0;
}

int re5_host_thread_run(void (*fn)(void *), void *arg, size_t stack_bytes)
{
    trampoline tr = {fn, arg};
    HANDLE h = CreateThread(NULL, stack_bytes, host_entry, &tr, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!h) return -1;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    return 0;
}

static DWORD WINAPI host_entry_detached(LPVOID p)
{
    trampoline tr = *(trampoline *)p;
    free(p);
    stack_guarantee();
    tr.fn(tr.arg);
    return 0;
}

int re5_host_thread_start(void (*fn)(void *), void *arg, size_t stack_bytes)
{
    trampoline *tr = malloc(sizeof *tr);
    if (!tr) return -1;
    *tr = (trampoline){fn, arg};
    HANDLE h = CreateThread(NULL, stack_bytes, host_entry_detached, tr, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!h) { free(tr); return -1; }
    CloseHandle(h);
    return 0;
}
#else
static void *host_entry(void *p)
{
    trampoline *tr = p;
    tr->fn(tr->arg);
    return NULL;
}

int re5_host_thread_run(void (*fn)(void *), void *arg, size_t stack_bytes)
{
    trampoline tr = {fn, arg};
    pthread_attr_t a;
    pthread_t th;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack_bytes);
    int rc = pthread_create(&th, &a, host_entry, &tr);
    pthread_attr_destroy(&a);
    if (rc != 0) return -1;
    pthread_join(th, NULL);
    return 0;
}

static void *host_entry_detached(void *p)
{
    trampoline tr = *(trampoline *)p;
    free(p);
    re5_perf_thread_start();   /* não herda a afinidade de quem criou (a principal fica presa nos núcleos grandes) */
    tr.fn(tr.arg);
    return NULL;
}

int re5_host_thread_start(void (*fn)(void *), void *arg, size_t stack_bytes)
{
    trampoline *tr = malloc(sizeof *tr);
    if (!tr) return -1;
    *tr = (trampoline){fn, arg};
    pthread_attr_t a;
    pthread_t th;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack_bytes);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &a, host_entry_detached, tr);
    pthread_attr_destroy(&a);
    if (rc != 0) { free(tr); return -1; }
    return 0;
}
#endif
