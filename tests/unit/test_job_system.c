/*
 * Job system do jogo (0x00427450 / 0x00427870 / 0x004275C0) contra o kernel32 do runtime: o despachante e os
 * workers são refeitos aqui chamada por chamada como no x86, com os mesmos endereços de retorno e registradores
 * que o kernel32_sync.c reconhece. Confere, lote a lote, que cada job rodou exatamente uma vez, no participante
 * certo (modos 0-3), que nenhum worker mexeu em nada depois de o despachante voltar, e que nada trava (uma
 * vigia derruba o teste sem progresso: a espera do jogo não tem prazo).
 *
 *   test_job_system [segundos de estresse]     RE5_JOB_WAKE, RE5_JOB_FAN, RE5_WAITALL_LAZY valem aqui
 */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "re5/log.h"
#include "re5/runtime.h"
#include "re5/stats.h"
#include "re5/thread.h"
#include "../../runtime/src/core/host_sync.h"

const re5_func_entry re5_lifted_table[1];
const uint32_t re5_lifted_count = 0;

void re5_k32_job_stats(uint64_t out[6]);

static re5_thread *T;
static uint32_t OBJ, g_set, g_reset, g_wait1, g_waitn, g_inc;
static volatile uint32_t g_progress, g_quit;
static volatile uint32_t g_ran[64], g_who[64];
static volatile uint32_t g_inside, g_grow, g_spin_max;

#define PART(k) (OBJ + 0x10098u + 0x28u * (k))

/* Chamada de import com o endereço de retorno dado, como o código gerado a faz. */
static uint32_t icall(CPU *c, uint32_t thunk, uint32_t ret, int n, const uint32_t *a)
{
    uint32_t esp0 = c->esp;
    for (int i = n; i-- > 0;) { c->esp -= 4; wr32(c->esp, a[i]); }
    c->esp -= 4;
    wr32(c->esp, ret);
    dispatch(c, thunk);
    CHECK_EQ_U32(c->esp, esp0);
    return c->eax;
}
#define ICALL(c, th, ret, ...) \
    icall(c, th, ret, (int)(sizeof((uint32_t[]){__VA_ARGS__}) / 4), (const uint32_t[]){__VA_ARGS__})

static void job(uint32_t i, uint32_t part)
{
    static volatile uint32_t sink;
    uint32_t x = i * 7919u + g_ran[i], n = g_spin_max ? (x * 2654435761u >> 16) % g_spin_max : 0;
    for (uint32_t k = 0; k < n; k++) sink += k;
    g_who[i] = part;
    /* Um job que cria mais trabalho no meio do lote (modos 4-7): o número de jobs cresce. */
    if (g_grow && i == 0) __atomic_store_n((uint32_t *)re5_g2h(OBJ + 0x80), g_grow, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_ran[i], 1u, __ATOMIC_SEQ_CST);
}

/* 0x004275C0 */
static void run_part(CPU *c, uint32_t me)
{
    uint32_t idx = rd32(me + 0x14), nt = rd32(OBJ + 0x8C), mode = rd32(OBJ + 0x88);
    uint32_t cnt = __atomic_load_n((uint32_t *)re5_g2h(OBJ + 0x80), __ATOMIC_SEQ_CST);
    if (mode > 7) return;
    if (mode < 4) {
        for (uint32_t i = 0; i < cnt; i++)
            if (i % nt == idx) job(i, idx);
        return;
    }
    while ((int32_t)rd32(OBJ + 0x84) < (int32_t)cnt) {
        uint32_t j = ICALL(c, g_inc, 0x00427723u, OBJ + 0x84);
        if ((int32_t)j > (int32_t)cnt) return;
        job(j - 1, idx);
    }
}

/* 0x00427870 */
static void worker_fn(CPU *c)
{
    uint32_t me = re5_arg(c, 0);
    ICALL(c, g_set, 0x00427882u, rd32(me + 0xC));
    while (!rd8(me + 0x24)) {
        if (ICALL(c, g_wait1, 0x0042789Eu, rd32(me + 8), 0xFFFFFFFFu)) continue;
        ICALL(c, g_reset, 0x004278A8u, rd32(me + 8));
        __atomic_add_fetch(&g_inside, 1u, __ATOMIC_SEQ_CST);
        run_part(c, me);
        __atomic_sub_fetch(&g_inside, 1u, __ATOMIC_SEQ_CST);
        ICALL(c, g_set, 0x004278B5u, rd32(me + 0xC));
    }
    c->eax = 0;
}

/* 0x00427450, o ramo com mais de um job e mais de um participante. */
static void run_batch(CPU *c)
{
    uint32_t n = rd32(OBJ + 0x8C), nh = 0, frame = c->esp - 0x40, esp0 = c->esp;
    uint8_t on[8] = {0};
    wr32(OBJ + 0x84, 0);
    c->esp = frame - 0x20;
    c->esi = OBJ;
    for (uint32_t k = 1; k < n; k++) {
        c->ebp = k;
        c->edi = PART(k) + 0xC;
        on[k] = rd8(c->edi + 0x14) & 1u;
        if (!on[k]) continue;
        ICALL(c, g_reset, 0x004274F4u, rd32(c->edi));
        ICALL(c, g_set, 0x004274FEu, rd32(c->edi - 4));
    }
    run_part(c, PART(0));
    for (uint32_t k = 1; k < n; k++)
        if (on[k]) wr32(frame + 4 * nh++, rd32(PART(k) + 0xC));
    c->esi = OBJ;
    if (nh) CHECK_EQ_U32(ICALL(c, g_waitn, 0x0042755Bu, nh, frame, 1u, 0xFFFFFFFFu), 0);
    wr32(OBJ + 0x80, 0);
    c->esp = esp0;
}

static void watchdog(void *arg)
{
    (void)arg;
    uint32_t last = 0xFFFFFFFFu;
    for (int idle = 0; !g_quit; ) {
        re5_host_sleep_ms(1000);
        if (g_progress != last) { last = g_progress; idle = 0; continue; }
        if (++idle < 15) continue;
        fprintf(stderr, "TRAVOU no lote %u: modo %u, jobs %u, cursor %u, participantes %u\n", last,
                rd32(OBJ + 0x88), rd32(OBJ + 0x80), rd32(OBJ + 0x84), rd32(OBJ + 0x8C));
        abort();
    }
}

static uint32_t g_rng = 0x1234567u;
static uint32_t rnd(uint32_t n) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng % n; }

/* Um lote e a conferência. Com `grow`, o job 0 aumenta o número de jobs. */
static int batch(CPU *c, uint32_t mode, uint32_t nt, uint32_t cnt, uint32_t grow, uint32_t offmask)
{
    for (uint32_t k = 1; k < 8; k++) wr8(PART(k) + 0x20, (uint8_t)!(offmask & (1u << k)));
    for (uint32_t i = 0; i < 64; i++) g_ran[i] = 0;
    g_grow = grow;
    wr32(OBJ + 0x88, mode);
    wr32(OBJ + 0x8C, nt);
    wr32(OBJ + 0x80, cnt);
    run_batch(c);
    g_progress++;
    uint32_t top = grow ? grow : cnt;
    if (mode > 7) top = 0;
    int ok = __atomic_load_n(&g_inside, __ATOMIC_SEQ_CST) == 0;
    for (uint32_t i = 0; i < 64; i++) {
        uint32_t ran = g_ran[i];
        /* Participante desligado (modos 0-3): os jobs dele não rodam, como no jogo. Jobs criados no meio só
         * rodam se alguém leu o número novo: 0 ou 1 vez. */
        if (i >= cnt) ok = ok && (i < top ? ran <= 1 : ran == 0);
        else if (mode < 4 && (offmask & (1u << (i % nt)))) ok = ok && ran == 0;
        else ok = ok && ran == (i < top);
        if (ok && ran && mode < 4) ok = g_who[i] == i % nt;
    }
    if (!ok) fprintf(stderr, "lote %u: modo %u, participantes %u, jobs %u (cresce para %u), desligados 0x%X\n",
                     g_progress, mode, nt, cnt, grow, offmask);
    return ok;
}

static void bench(CPU *c, const char *what, uint32_t mode, uint32_t cnt, uint32_t spin)
{
    enum { N = 4000 };
    g_spin_max = spin;
    uint64_t s0[6], s1[6], t0;
    re5_k32_job_stats(s0);
    t0 = re5_stat_now_ns();
    for (int i = 0; i < N; i++) CHECK(batch(c, mode, 8, cnt, 0, 0));
    uint64_t dt = re5_stat_now_ns() - t0;
    re5_k32_job_stats(s1);
    printf("%-34s %7.1f us/lote | por lote: acordados %.2f, pela principal %.2f, dispensados %.2f\n", what,
           dt / 1e3 / N, (double)(s1[2] - s0[2]) / N, (double)(s1[3] - s0[3]) / N, (double)(s1[4] - s0[4]) / N);
}

/* Custo de uma chamada de import do jogo, em ns (dispatch + thunk + handler). */
static void bench_call(CPU *c, const char *name, uint32_t arg)
{
    enum { N = 2000000 };
    uint32_t th = re5_import_bind("kernel32.dll", name, 0), esp0 = c->esp;
    static const void *site;
    uint64_t t0 = re5_stat_now_ns();
    for (int i = 0; i < N; i++) {
        c->esp = esp0 - 8;
        wr32(c->esp + 4, arg);
        wr32(c->esp, 0x00401000u);
        dispatch_ic(c, th, &site);
    }
    c->esp = esp0;
    printf("%-34s %7.1f ns/chamada\n", name, (double)(re5_stat_now_ns() - t0) / N);
}

int main(int argc, char **argv)
{
    CHECK(re5_runtime_init() == 0);
    CHECK(re5_process_init(0x00400000u) == 0);
    T = re5_thread_attach(1u << 20);
    CHECK(T != NULL);
    CPU *c = &T->cpu;
    CHECK(re5_mem_map_fixed(0x01230000u, 0x10000u, RE5_PAGE_READWRITE, "ponteiro do job system") == 0);
    OBJ = re5_mem_alloc(0x20000u, RE5_PAGE_READWRITE, "job system");
    wr32(0x012340A4u, OBJ);
    g_set = re5_import_bind("kernel32.dll", "SetEvent", 0);
    g_reset = re5_import_bind("kernel32.dll", "ResetEvent", 0);
    g_wait1 = re5_import_bind("kernel32.dll", "WaitForSingleObject", 0);
    g_waitn = re5_import_bind("kernel32.dll", "WaitForMultipleObjects", 0);
    g_inc = re5_import_bind("kernel32.dll", "InterlockedIncrement", 0);
    uint32_t create = re5_import_bind("kernel32.dll", "CreateEventA", 0);
    uint32_t mkthr = re5_import_bind("kernel32.dll", "CreateThread", 0);
    uint32_t fn = re5_thunk_new("teste!worker", worker_fn, 4, NULL);
    re5_thunk_set_flags(fn, RE5_THUNK_NOLOCK);
    uint32_t th[8] = {0};
    CHECK(re5_host_thread_start(watchdog, NULL, 1u << 20) == 0);
    for (uint32_t k = 0; k < 8; k++) wr32(PART(k) + 0x14, k);
    for (uint32_t k = 1; k < 8; k++) {
        wr32(PART(k) + 8, ICALL(c, create, 0x427922u, 0u, 0u, 0u, 0u));
        wr32(PART(k) + 0xC, ICALL(c, create, 0x42792Fu, 0u, 0u, 0u, 0u));
        wr8(PART(k) + 0x24, 0);
        th[k] = ICALL(c, mkthr, 0x427967u, 0u, 0u, fn, PART(k), 0u, 0u);
        CHECK_EQ_U32(ICALL(c, g_wait1, 0x4279E3u, rd32(PART(k) + 0xC), 0xFFFFFFFFu), 0);
    }

    /* Estresse: tudo sorteado, inclusive o tamanho dos jobs (de nada a dezenas de µs). */
    double secs = argc > 1 ? atof(argv[1]) : 6.0;
    uint64_t end = re5_stat_now_ns() + (uint64_t)(secs * 1e9);
    int ok = 1;
    while (ok && re5_stat_now_ns() < end) {
        static const uint32_t spins[] = {0, 0, 200, 3000, 30000};
        g_spin_max = spins[rnd(5)];
        for (int i = 0; i < 200 && ok; i++) {
            uint32_t mode = rnd(33) == 32 ? 9 : rnd(8), cnt = 2 + rnd(i & 1 ? 6 : 40);
            uint32_t grow = mode >= 4 && mode < 8 && rnd(4) == 0 ? cnt + 1 + rnd(12) : 0;
            ok = batch(c, mode, 2 + rnd(7), cnt, grow, rnd(4) ? 0 : (uint32_t)rnd(128) << 1);
            if (rnd(64) == 0) re5_host_sleep_ms(1);
        }
    }
    CHECK(ok);
    printf("estresse: %u lotes em %.1f s, nenhum job perdido ou repetido\n", g_progress, secs);

    if (ok && secs >= 1.0) {
        bench(c, "2 jobs vazios, modo cursor", 4, 2, 0);
        bench(c, "3 jobs curtos, modo cursor", 4, 3, 3000);
        bench(c, "16 jobs curtos, modo cursor", 4, 16, 3000);
        bench(c, "40 jobs médios, modo cursor", 4, 40, 30000);
        bench(c, "8 jobs curtos, modo fixo", 0, 8, 3000);
        uint32_t tls = icall(c, re5_import_bind("kernel32.dll", "TlsAlloc", 0), 0x00401000u, 0, NULL);
        bench_call(c, "GetCurrentThreadId", 0);
        bench_call(c, "TlsGetValue", tls);
        bench_call(c, "InterlockedIncrement", OBJ + 0x10);
    }
    uint64_t st[6];
    re5_k32_job_stats(st);
    const char *w = getenv("RE5_JOB_WAKE");
    if (!w || *w == '0') CHECK(st[0] == 0);              /* o jeito antigo não passa por aqui */
    else CHECK(st[0] > 0 && st[2] > 0);
    if (w && *w == '2') CHECK(st[4] > 0 && st[5] > 0); /* dispensou quem não começou; e acordou quem o lote que cresceu pediu */

    for (uint32_t k = 1; k < 8; k++) {
        wr8(PART(k) + 0x24, 1);
        wr32(OBJ + 0x80, 0);
        ICALL(c, g_set, 0x4279F1u, rd32(PART(k) + 8));
        CHECK_EQ_U32(ICALL(c, g_wait1, 0x4279F1u, th[k], 0xFFFFFFFFu), 0);
    }
    g_quit = 1;
    CHECK_DONE();
}
