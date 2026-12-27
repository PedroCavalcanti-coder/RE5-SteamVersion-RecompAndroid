/*
 * kernel32_sync.c - seções críticas, TLS, Interlocked e objetos de espera
 * (eventos, mutexes, semáforos) - Fase 3, etapa 3.2.
 *
 * Com o lock global do guest (D5), só uma thread executa código do guest por
 * vez; o que precisa de cuidado é ESPERAR: quem espera solta o lock do guest
 * (RE5_BLOCKING_BEGIN/END), senão o dono do recurso nunca roda.
 *
 *   CRITICAL_SECTION  estado na própria estrutura do guest (OwningThread,
 *                     RecursionCount), protegido por mutexes do host por faixa
 *                     de endereço, sem o lock do HLE; quem espera dorme numa
 *                     fila e o Leave passa a seção direto para o primeiro.
 *   eventos etc.      objetos do host atrás de HANDLEs; um mutex global (g_mu)
 *                     guarda o estado de todos (o WaitAll vê todos de uma vez).
 *                     Cada espera tem variável de condição própria e se inscreve
 *                     na lista do objeto: o sinal acorda só quem espera aquele
 *                     objeto. Antes, uma variável de condição global com
 *                     broadcast acordava toda thread parada a cada SetEvent.
 *                     Sinalizar e esperar não pegam o lock do HLE: g_mu e o
 *                     mutex da tabela de handles já protegem tudo o que mexem
 *                     (SetEvent segurava o lock global; RE5_PROFILE, Fase 4).
 */
#include <stdlib.h>

#include "kernel32_internal.h"
#include "../core/host_sync.h"
#include "re5/stats.h"
#include "re5/fast_tls.h"

#define K32_WAIT_OBJECT_0  0x00000000u
#define K32_WAIT_ABANDONED 0x00000080u
#define K32_WAIT_TIMEOUT   0x00000102u
#define K32_WAIT_FAILED    0xFFFFFFFFu
#define K32_INFINITE_MS    0xFFFFFFFFu
#define PUMP_SLICE_MS      10u   /* thread da janela: mensagens do Windows a cada 10 ms numa espera */
#define K32_ERROR_ALREADY_EXISTS 183u
#define K32_ERROR_NOT_OWNER      288u
#define K32_ERROR_TOO_MANY_POSTS 298u
#define K32_ERROR_INVALID_HANDLE 6u

static uint32_t cur_tid(void)
{
    re5_thread *t = re5_thread_current();
    return t ? t->tid : 0;
}

/* O mesmo, para o caminho quente: sem TLS (re5_thread_of). */
static inline uint32_t tid_of(const CPU *c)
{
    re5_thread *t = re5_thread_of(c);
    return t ? t->tid : 0;
}

/* ---- CRITICAL_SECTION (x86): DebugInfo, LockCount, RecursionCount,
 *      OwningThread, LockSemaphore, SpinCount ----
 *
 * Sem o lock do HLE (RE5_THUNK_NOLOCK): o estado de cada seção é protegido por
 * um de CS_STRIPES mutexes do host, escolhido pelo endereço, e quem espera
 * dorme na variável de condição da faixa até o Leave entregar a seção a ele.
 * Medido no carregamento (RE5_PROFILE): 48% das amostras eram threads esperando
 * o lock global só para entrar no EnterCriticalSection, e quem esperava a seção
 * girava com Sleep(1). */

#define CS_LOCKCOUNT 4u
#define CS_RECURSION 8u
#define CS_OWNER     12u
#define CS_SPIN      20u

/* Filas de espera das seções disputadas, no host (o guest não vê): quem chega
 * primeiro recebe a seção do Leave. Sem isso, uma thread que só faz
 * Enter/Leave em laço nunca deixa a outra entrar. */
#define CS_STRIPES 64
#define CS_QUEUES  8      /* seções disputadas ao mesmo tempo por faixa */
#define CS_QLEN    32
/* Modo hle: quem dorme numa seção, na pilha dela, com variável de condição própria. */
typedef struct { re5_cond cv; } cs_waiter;
typedef struct {
    uint32_t cs, n;
    uint32_t tid[CS_QLEN];
    cs_waiter *w[CS_QLEN];     /* modo hle */
} cs_queue;
typedef struct {
    re5_mutex mu;
    re5_cond  cv;              /* modo global */
    cs_queue  q[CS_QUEUES];
    volatile uint32_t nwait;   /* modo hle: threads dormindo nesta faixa (atômico) */
} cs_stripe;
static cs_stripe g_cs[CS_STRIPES];
static volatile int g_cs_ready;
static re5_mutex g_cs_init_mu;

static cs_stripe *stripe_of(uint32_t cs)
{
    if (!g_cs_ready) {
        static volatile int once;
        if (!once) {   /* a primeira chamada vem do CRT, antes de haver outra thread */
            re5_mutex_init(&g_cs_init_mu);
            once = 1;
        }
        re5_mutex_lock(&g_cs_init_mu);
        if (!g_cs_ready) {
            for (int i = 0; i < CS_STRIPES; i++) {
                re5_mutex_init(&g_cs[i].mu);
                re5_cond_init(&g_cs[i].cv);
            }
            g_cs_ready = 1;
        }
        re5_mutex_unlock(&g_cs_init_mu);
    }
    return &g_cs[(cs >> 3) % CS_STRIPES];
}

static void cs_init(uint32_t cs, uint32_t spin)
{
    k32_w32(cs, 0xFFFFFFFFu);
    k32_w32(cs + CS_LOCKCOUNT, 0xFFFFFFFFu);
    k32_w32(cs + CS_RECURSION, 0);
    k32_w32(cs + CS_OWNER, 0);
    k32_w32(cs + 16, 0);
    k32_w32(cs + CS_SPIN, spin);
}

/* Com o mutex da faixa. */
static int cs_try_locked(uint32_t cs, uint32_t tid)
{
    uint32_t owner = k32_r32(cs + CS_OWNER);
    if (owner && owner != tid) return 0;
    k32_w32(cs + CS_OWNER, tid);
    k32_w32(cs + CS_RECURSION, k32_r32(cs + CS_RECURSION) + 1);
    k32_w32(cs + CS_LOCKCOUNT, k32_r32(cs + CS_LOCKCOUNT) + 1);
    return 1;
}

static cs_queue *csq_find(cs_stripe *s, uint32_t cs, int create)
{
    cs_queue *empty = NULL;
    for (int i = 0; i < CS_QUEUES; i++) {
        if (s->q[i].n && s->q[i].cs == cs) return &s->q[i];
        if (!s->q[i].n && !empty) empty = &s->q[i];
    }
    if (!create) return NULL;
    if (!empty) re5_fatal("kernel32", "mais de %d seções críticas disputadas ao mesmo tempo numa faixa", CS_QUEUES);
    empty->cs = cs;
    return empty;
}

static void k_InitializeCriticalSection(CPU *c) { cs_init(re5_arg(c, 0), 0); }

static void k_InitializeCriticalSectionAndSpinCount(CPU *c)
{
    cs_init(re5_arg(c, 0), re5_arg(c, 1));
    c->eax = 1;
}

static void k_DeleteCriticalSection(CPU *c)
{
    uint32_t cs = re5_arg(c, 0);
    memset(re5_g2h(cs), 0, 24);
}

/* Contenção de seções críticas: quantas vezes cada CS bloqueou uma thread */
typedef struct {
    uint32_t cs;
    uint32_t count;
    uint32_t last_waiter;
    uint32_t last_owner;
    uint32_t spin;           /* SpinCount que o jogo deu à seção */
    /* De onde o jogo chamou o EnterCriticalSection que bloqueou (endereço de retorno no guest):
     * as seções disputadas moram no heap e mudam de endereço a cada execução, mas o ponto de
     * chamada diz qual classe/lock é. Até 4 pontos por seção. */
    uint32_t site[4], site_n[4];
} k32_cs_contention;
#define K32_CS_CONTEND_MAX 128
static k32_cs_contention g_cs_contend[K32_CS_CONTEND_MAX];
static uint64_t g_cs_contend_total;
static re5_mutex g_cs_contend_mu;
static int g_cs_contend_mu_ready;

/* Só com RE5_PROFILE ou RE5_CS_STATS: o registro passa por um mutex global e a contenção
 * chega a ~10 mil por segundo no jogo. */
static int cs_stats_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *p = getenv("RE5_PROFILE"), *s = getenv("RE5_CS_STATS");
        on = (p && *p && *p != '0') || (s && *s && *s != '0');
    }
    return on;
}

static void cs_record_contention(uint32_t cs, uint32_t waiter, uint32_t owner, uint32_t site)
{
    if (!cs_stats_on()) return;
    if (!g_cs_contend_mu_ready) {
        static volatile int once;
        if (!once) {
            re5_mutex_init(&g_cs_contend_mu);
            g_cs_contend_mu_ready = 1;
            once = 1;
        }
    }
    re5_mutex_lock(&g_cs_contend_mu);
    g_cs_contend_total++;
    uint32_t h = (cs >> 4) % K32_CS_CONTEND_MAX;
    for (uint32_t i = 0; i < K32_CS_CONTEND_MAX; i++, h = (h + 1) % K32_CS_CONTEND_MAX) {
        if (g_cs_contend[h].cs == cs || !g_cs_contend[h].cs) {
            g_cs_contend[h].cs = cs;
            g_cs_contend[h].count++;
            g_cs_contend[h].last_waiter = waiter;
            g_cs_contend[h].last_owner = owner;
            g_cs_contend[h].spin = k32_r32(cs + CS_SPIN);
            k32_cs_contention *e = &g_cs_contend[h];
            for (int j = 0; j < 4; j++) {
                if (e->site[j] == site || !e->site_n[j]) {
                    e->site[j] = site;
                    e->site_n[j]++;
                    break;
                }
            }
            break;
        }
    }
    re5_mutex_unlock(&g_cs_contend_mu);
}

uint32_t re5_k32_cs_contend_count(uint32_t cs)
{
    if (!g_cs_contend_mu_ready) return 0;
    re5_mutex_lock(&g_cs_contend_mu);
    uint32_t h = (cs >> 4) % K32_CS_CONTEND_MAX;
    uint32_t res = 0;
    for (uint32_t i = 0; i < K32_CS_CONTEND_MAX; i++, h = (h + 1) % K32_CS_CONTEND_MAX) {
        if (g_cs_contend[h].cs == cs) {
            res = g_cs_contend[h].count;
            break;
        }
        if (!g_cs_contend[h].cs) break;
    }
    re5_mutex_unlock(&g_cs_contend_mu);
    return res;
}

void re5_k32_cs_contend_report(void)
{
    if (!g_cs_contend_mu_ready || !g_cs_contend_total) return;
    re5_mutex_lock(&g_cs_contend_mu);
    RE5_INFO("profile", "  seções críticas com mais bloqueios (%llu contenções):",
             (unsigned long long)g_cs_contend_total);
    for (int k = 0; k < 6; k++) {
        uint32_t best = 0, bi = 0;
        for (uint32_t i = 0; i < K32_CS_CONTEND_MAX; i++) {
            if (g_cs_contend[i].count > best) {
                best = g_cs_contend[i].count;
                bi = i;
            }
        }
        if (!best) break;
        uint32_t cs = g_cs_contend[bi].cs;
        const char *nm = re5_name_lookup(cs);
        RE5_INFO("profile", "    %7u bloqueios: CS 0x%08X SpinCount %u (último dono tid 0x%X, garçom tid 0x%X)%s%s",
                 best, cs, g_cs_contend[bi].spin & 0x00FFFFFFu, g_cs_contend[bi].last_owner, g_cs_contend[bi].last_waiter,
                 nm ? "  " : "", nm ? nm : "");
        for (int j = 0; j < 4 && g_cs_contend[bi].site_n[j]; j++) {
            const char *fn = re5_name_lookup(g_cs_contend[bi].site[j]);
            RE5_INFO("profile", "             chamada de 0x%08X: %u%s%s", g_cs_contend[bi].site[j],
                     g_cs_contend[bi].site_n[j], fn ? "  " : "", fn ? fn : "");
        }
        g_cs_contend[bi].count = 0;
    }
    g_cs_contend_total = 0;
    memset(g_cs_contend, 0, sizeof g_cs_contend);
    re5_mutex_unlock(&g_cs_contend_mu);
}

static void cs_enter_global(CPU *c)
{
    uint32_t cs = re5_arg(c, 0), tid = cur_tid();
    cs_stripe *s = stripe_of(cs);
    re5_mutex_lock(&s->mu);
    if (cs_try_locked(cs, tid)) {
        re5_mutex_unlock(&s->mu);
        return;
    }
    uint32_t owner = k32_r32(cs + CS_OWNER);
    cs_record_contention(cs, tid, owner, k32_r32(c->esp));
    cs_queue *q = csq_find(s, cs, 1);
    if (q->n == CS_QLEN) re5_fatal("kernel32", "mais de %d threads esperando a seção 0x%08X", CS_QLEN, cs);
    q->tid[q->n++] = tid;
    re5_mutex_unlock(&s->mu);
    re5_thread *t = re5_thread_current();
    if (t) {
        t->cs_waiting = cs;
        t->cs_owner = owner;
    }
    /* O Leave do dono põe esta thread como dona (recursão 1) quando chegar a vez
     * dela. Sem o lock do guest (modo global) e sem o mutex da faixa na ordem
     * guest -> faixa, nunca o contrário. */
    RE5_BLOCKING_BEGIN();
    int pump = re5_thread_has_pump();
    re5_mutex_lock(&s->mu);
    while (k32_r32(cs + CS_OWNER) != tid) {
        if (t) t->cs_owner = k32_r32(cs + CS_OWNER);
        if (re5_cond_wait_ms(&s->cv, &s->mu, pump ? PUMP_SLICE_MS : K32_INFINITE_MS) && pump &&
            k32_r32(cs + CS_OWNER) != tid) {
            re5_mutex_unlock(&s->mu);   /* thread da janela: o Windows não a marca travada */
            re5_thread_pump();
            re5_mutex_lock(&s->mu);
        }
    }
    re5_mutex_unlock(&s->mu);
    if (t) {
        t->cs_waiting = 0;
        t->cs_owner = 0;
    }
    RE5_BLOCKING_END();
}

static void cs_tryenter_global(CPU *c)
{
    uint32_t cs = re5_arg(c, 0);
    cs_stripe *s = stripe_of(cs);
    re5_mutex_lock(&s->mu);
    c->eax = (uint32_t)cs_try_locked(cs, cur_tid());
    re5_mutex_unlock(&s->mu);
}

static void cs_leave_global(CPU *c)
{
    uint32_t cs = re5_arg(c, 0), tid = cur_tid();
    cs_stripe *s = stripe_of(cs);
    re5_mutex_lock(&s->mu);
    uint32_t owner = k32_r32(cs + CS_OWNER), rec = k32_r32(cs + CS_RECURSION);
    if (owner != tid || !rec) {
        re5_mutex_unlock(&s->mu);
        re5_fatal("kernel32", "LeaveCriticalSection(0x%08X) pela thread 0x%X, dona 0x%X (recursão %u)", cs, tid,
                  owner, rec);
    }
    k32_w32(cs + CS_RECURSION, --rec);
    k32_w32(cs + CS_LOCKCOUNT, k32_r32(cs + CS_LOCKCOUNT) - 1);
    if (!rec) {
        cs_queue *q = csq_find(s, cs, 0);
        uint32_t next = 0;
        if (q) {
            next = q->tid[0];
            memmove(q->tid, q->tid + 1, (q->n - 1) * sizeof q->tid[0]);
            q->n--;
        }
        k32_w32(cs + CS_OWNER, next);
        if (next) {
            k32_w32(cs + CS_RECURSION, 1);
            k32_w32(cs + CS_LOCKCOUNT, k32_r32(cs + CS_LOCKCOUNT) + 1);
            re5_cond_broadcast(&s->cv);
        }
    }
    re5_mutex_unlock(&s->mu);
}

/* ---- modo hle: seção crítica como a do Windows ----
 *
 * O caminho global acima entrega a seção direto à próxima thread da fila: com o lock do guest
 * revezando as threads, sem isso uma thread em laço Enter/Leave nunca deixa a outra entrar.
 * No modo hle, porém, a entrega direta é um "lock convoy": a seção fica com uma thread que
 * ainda está dormindo, e até ela acordar (microssegundos) ninguém a usa, nem quem acabou de
 * soltá-la e quer entrar de novo. RE5_PROFILE no re5vk (2026-11-03): 45% das esperas da thread
 * principal eram EnterCriticalSection, contra os workers do job system, em seções seguradas por
 * instantes (8 a 10 mil bloqueios por segundo).
 *
 * Aqui, como no Windows desde o Vista: a seção livre se pega com um CAS no OwningThread (sem
 * mutex); ocupada, a thread gira até o SpinCount do jogo antes de dormir; o Leave solta a seção
 * e acorda uma só das threads que dormem nela, que disputa com quem chegar. Sem sinal perdido:
 * quem vai dormir conta-se em nwait (seq_cst) antes de tentar o CAS de novo; o Leave zera o
 * dono (seq_cst) antes de ler nwait e sinaliza sob o mutex da faixa, que quem dorme só larga
 * dentro do cond_wait. */

#define CS_SPIN_DEFAULT 256u    /* seção sem SpinCount (InitializeCriticalSection) */
#define CS_SPIN_MAX     4000u   /* o teto do heap do Windows */

/* RE5_CS_SPIN=<n>: força o giro de toda seção (para o A/B; 0 = dorme direto). */
static uint32_t cs_spin_override(uint32_t spin)
{
    static int64_t forced = -2;
    if (forced == -2) {
        const char *e = getenv("RE5_CS_SPIN");
        forced = e && *e ? (int64_t)strtoul(e, NULL, 10) : -1;
        if (forced >= 0) RE5_INFO("kernel32", "RE5_CS_SPIN=%lld: giro fixo nas seções críticas", (long long)forced);
    }
    return forced >= 0 ? (uint32_t)forced : spin;
}

static inline void cs_pause(void)
{
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

static int cs_hle_try(uint32_t cs, uint32_t tid)
{
    volatile uint32_t *own = (volatile uint32_t *)re5_g2h(cs + CS_OWNER);
    uint32_t o = __atomic_load_n(own, __ATOMIC_SEQ_CST);
    if (o == tid) {   /* recursão: só a dona escreve RecursionCount */
        k32_w32(cs + CS_RECURSION, k32_r32(cs + CS_RECURSION) + 1);
    } else {
        uint32_t z = 0;
        if (o || !__atomic_compare_exchange_n(own, &z, tid, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return 0;
        k32_w32(cs + CS_RECURSION, 1);
    }
    __atomic_add_fetch((volatile uint32_t *)re5_g2h(cs + CS_LOCKCOUNT), 1u, __ATOMIC_RELAXED);
    return 1;
}

static void cs_enter_hle(CPU *c)
{
    uint32_t cs = re5_arg(c, 0), tid = tid_of(c);
    if (cs_hle_try(cs, tid)) return;
    volatile uint32_t *own = (volatile uint32_t *)re5_g2h(cs + CS_OWNER);
    cs_record_contention(cs, tid, *own, k32_r32(c->esp));
    uint32_t spin = k32_r32(cs + CS_SPIN) & 0x00FFFFFFu;   /* os bits altos são flags */
    if (!spin) spin = CS_SPIN_DEFAULT;
    if (spin > CS_SPIN_MAX) spin = CS_SPIN_MAX;
    spin = cs_spin_override(spin);
    for (uint32_t i = 0; i < spin; i++) {
        cs_pause();
        if (!__atomic_load_n(own, __ATOMIC_RELAXED) && cs_hle_try(cs, tid)) return;
    }
    cs_stripe *s = stripe_of(cs);
    cs_waiter me;
    re5_cond_init(&me.cv);
    re5_thread *t = re5_thread_of(c);
    const char *prev_name = t ? t->thunk : NULL;   /* o atalho (RE5_THUNK_FAST) não grava o nome; quem dorme grava */
    if (t) {
        t->thunk = "kernel32.dll!EnterCriticalSection";
        t->cs_waiting = cs;
        t->cs_owner = *own;
    }
    RE5_BLOCKING_BEGIN();
    int pump = re5_thread_has_pump();
    re5_mutex_lock(&s->mu);
    __atomic_add_fetch(&s->nwait, 1u, __ATOMIC_SEQ_CST);
    cs_queue *q = csq_find(s, cs, 1);
    if (q->n == CS_QLEN) re5_fatal("kernel32", "mais de %d threads esperando a seção 0x%08X", CS_QLEN, cs);
    q->tid[q->n] = tid;
    q->w[q->n++] = &me;
    while (!cs_hle_try(cs, tid)) {
        if (t) t->cs_owner = *own;
        if (re5_cond_wait_ms(&me.cv, &s->mu, pump ? PUMP_SLICE_MS : K32_INFINITE_MS) && pump) {
            re5_mutex_unlock(&s->mu);   /* thread da janela: o Windows não a marca travada */
            re5_thread_pump();
            re5_mutex_lock(&s->mu);
        }
    }
    q = csq_find(s, cs, 0);   /* a fila pode ter andado: tira esta thread de onde estiver */
    for (uint32_t i = 0; q && i < q->n; i++) {
        if (q->w[i] != &me) continue;
        memmove(q->tid + i, q->tid + i + 1, (q->n - 1 - i) * sizeof q->tid[0]);
        memmove(q->w + i, q->w + i + 1, (q->n - 1 - i) * sizeof q->w[0]);
        q->n--;
        break;
    }
    __atomic_sub_fetch(&s->nwait, 1u, __ATOMIC_SEQ_CST);
    re5_mutex_unlock(&s->mu);
    re5_cond_destroy(&me.cv);
    if (t) {
        t->thunk = prev_name;
        t->cs_waiting = 0;
        t->cs_owner = 0;
    }
    RE5_BLOCKING_END();
}

static void cs_leave_hle(CPU *c)
{
    uint32_t cs = re5_arg(c, 0), tid = tid_of(c);
    volatile uint32_t *own = (volatile uint32_t *)re5_g2h(cs + CS_OWNER);
    uint32_t owner = __atomic_load_n(own, __ATOMIC_RELAXED), rec = k32_r32(cs + CS_RECURSION);
    if (owner != tid || !rec)
        re5_fatal("kernel32", "LeaveCriticalSection(0x%08X) pela thread 0x%X, dona 0x%X (recursão %u)", cs, tid,
                  owner, rec);
    k32_w32(cs + CS_RECURSION, --rec);
    __atomic_sub_fetch((volatile uint32_t *)re5_g2h(cs + CS_LOCKCOUNT), 1u, __ATOMIC_RELAXED);
    if (rec) return;
    __atomic_store_n(own, 0u, __ATOMIC_SEQ_CST);
    cs_stripe *s = stripe_of(cs);
    if (!__atomic_load_n(&s->nwait, __ATOMIC_SEQ_CST)) return;
    re5_mutex_lock(&s->mu);
    cs_queue *q = csq_find(s, cs, 0);
    if (q && q->n) re5_cond_signal(&q->w[0]->cv);   /* uma só, a mais antiga */
    re5_mutex_unlock(&s->mu);
}

static void k_EnterCriticalSection(CPU *c)
{
    if (re5_guest_lock_mode_hle()) cs_enter_hle(c);
    else cs_enter_global(c);
}

static void k_TryEnterCriticalSection(CPU *c)
{
    if (re5_guest_lock_mode_hle()) c->eax = (uint32_t)cs_hle_try(re5_arg(c, 0), tid_of(c));
    else cs_tryenter_global(c);
}

static void k_LeaveCriticalSection(CPU *c)
{
    if (re5_guest_lock_mode_hle()) cs_leave_hle(c);
    else cs_leave_global(c);
}

/* ---- TLS: slots no TEB (fs:[0xE10]) ---- */

static uint64_t g_tls_used;

static void k_TlsAlloc(CPU *c)
{
    for (uint32_t i = 0; i < RE5_TLS_SLOTS; i++) {
        if (!(g_tls_used & (1ull << i))) {
            g_tls_used |= 1ull << i;
            re5_thread *t = re5_thread_current();
            if (t) k32_w32(t->teb + RE5_TEB_TLS_SLOTS + 4 * i, 0);
            c->eax = i;
            return;
        }
    }
    re5_fatal("kernel32", "TlsAlloc: os %u slots do TEB acabaram", RE5_TLS_SLOTS);
}

static int tls_ok(uint32_t i) { return i < RE5_TLS_SLOTS && (g_tls_used & (1ull << i)); }

static void k_TlsFree(CPU *c)
{
    uint32_t i = re5_arg(c, 0);
    if (!tls_ok(i)) { re5_set_last_error(K32_ERROR_INVALID_PARAMETER); c->eax = 0; return; }
    g_tls_used &= ~(1ull << i);
    c->eax = 1;
}

static void k_TlsGetValue(CPU *c)
{
    uint32_t i = re5_arg(c, 0);
    re5_thread *t = re5_thread_of(c);
    if (!tls_ok(i) || !t) { re5_set_last_error(K32_ERROR_INVALID_PARAMETER); c->eax = 0; return; }
    c->eax = k32_r32(t->teb + RE5_TEB_TLS_SLOTS + 4 * i);
    k32_w32(t->teb + RE5_TEB_LAST_ERROR, K32_ERROR_SUCCESS);   /* o Windows faz isso: 0 vira valor válido */
}

static void k_TlsSetValue(CPU *c)
{
    uint32_t i = re5_arg(c, 0);
    re5_thread *t = re5_thread_of(c);
    if (!tls_ok(i) || !t) { re5_set_last_error(K32_ERROR_INVALID_PARAMETER); c->eax = 0; return; }
    k32_w32(t->teb + RE5_TEB_TLS_SLOTS + 4 * i, re5_arg(c, 1));
    c->eax = 1;
}

/* ---- Interlocked: atômicos do host (RE5_THUNK_NOLOCK: o guest pode rodar em paralelo) ---- */

static volatile uint32_t *k32_atomic_at(uint32_t va) { return (volatile uint32_t *)re5_g2h(va); }

static void k_InterlockedIncrement(CPU *c) { c->eax = __atomic_add_fetch(k32_atomic_at(re5_arg(c, 0)), 1u, __ATOMIC_SEQ_CST); }

static void k_InterlockedDecrement(CPU *c) { c->eax = __atomic_sub_fetch(k32_atomic_at(re5_arg(c, 0)), 1u, __ATOMIC_SEQ_CST); }

static void k_InterlockedExchangeAdd(CPU *c)
{
    c->eax = __atomic_fetch_add(k32_atomic_at(re5_arg(c, 0)), re5_arg(c, 1), __ATOMIC_SEQ_CST);
}

/* ---- objetos de espera ---- */

/* ---- como uma thread dorme e é acordada (2026-12-19) ----
 *
 * Antes: cada espera tinha uma variável de condição na pilha, e quem sinalizava a acordava ainda
 * segurando g_mu (o mutex único de todos os objetos): a thread acordada tentava pegar g_mu, achava
 * ocupado e dormia de novo - dois acordares por passagem de bastão. No job system do RE5 (a thread
 * principal acorda 7 workers e espera todos, a cada lote; RE5_PROFILE de todas as threads) metade da
 * espera da principal era isso, com nenhum worker rodando.
 *
 * Agora cada thread tem um "estacionamento" (k32_waiter): uma palavra de estado onde ela dorme com
 * re5_addr_wait (WaitOnAddress / futex). Ele é alocado uma vez por thread do host e NUNCA liberado,
 * então quem sinaliza junta os estacionamentos sob g_mu, solta g_mu e só então acorda - sem lock na
 * mão. Acordar um estacionamento cuja espera já acabou (prazo, outro objeto) só dá um despertar à
 * toa na próxima espera daquela thread, que confere o estado de novo.
 * Protocolo: sob g_mu, quem vai dormir se inscreve e põe state = 0; solta g_mu; dorme enquanto
 * state == 0. Quem sinaliza muda o objeto, junta os inscritos sob g_mu e, fora dele, põe state = 1
 * e acorda. Como a inscrição e a coleta são sob g_mu, nenhum sinal se perde. */
typedef struct k32_waiter {
    volatile uint32_t  state;
    /* Acordar em árvore (job_wake, RE5_JOB_FAN): estacionamentos que esta thread acorda assim que ela acordar.
     * Gravado sob g_mu, só em quem está inscrito e com a vaga livre; tirado por troca atômica. */
    struct k32_waiter *kid[2];
} k32_waiter;
typedef struct k32_wnode {
    k32_waiter       *who;
    struct k32_wnode *next;
    struct wait_set  *all;   /* WaitAll: o conjunto inteiro (na pilha de quem espera); NULL = basta um */
} k32_wnode;

RE5_TLS_PTR(k32_waiter *, t_parker)

static k32_waiter *my_parker(void)
{
    k32_waiter *p = t_parker_get();
    if (__builtin_expect(!p, 0)) {
        p = calloc(1, sizeof *p);   /* uma por thread do host, nunca liberada (ver acima) */
        if (!p) re5_fatal("kernel32", "sem memória para a espera da thread");
        t_parker_set(p);
    }
    return p;
}

/* Inscritos a acordar depois de soltar g_mu. */
#define WAKE_MAX 64u
typedef struct { k32_waiter *w[WAKE_MAX]; uint32_t n; } wake_list;

static void wake_one(k32_waiter *p)
{
    __atomic_store_n(&p->state, 1u, __ATOMIC_RELEASE);
    re5_addr_wake_one(&p->state);
}

/* Esta thread acordou: passa o despertar adiante (job_wake). Sem lock. */
static void wake_kids(k32_waiter *me)
{
    for (int i = 0; i < 2; i++) {
        if (!__atomic_load_n(&me->kid[i], __ATOMIC_ACQUIRE)) continue;
        k32_waiter *k = __atomic_exchange_n(&me->kid[i], NULL, __ATOMIC_ACQ_REL);
        if (k) wake_one(k);
    }
}

/* Fora de g_mu: acorda quem foi juntado. */
static void wake_fire(wake_list *wl)
{
    for (uint32_t i = 0; i < wl->n; i++) wake_one(wl->w[i]);
    wl->n = 0;
}

typedef struct waitable {
    k32_wnode *waiters;            /* sob g_mu (escrita); lido atômico pelo SetEvent sem lock */
    re5_handle_type type;
    int      manual;               /* evento */
    int      signaled;             /* evento (atômico: SetEvent/ResetEvent/espera sem g_mu); thread: terminou */
    uint32_t owner, recursion;     /* mutex */
    int32_t  count, max;           /* semáforo */
    uint32_t tid, exit_code;       /* thread */
    uint32_t start, param, stack;
    int      suspend, running;     /* suspend: antes de começar; depois vale o da re5_thread */
    re5_thread *thr;               /* vivo enquanto !signaled (o detach vem depois) */
    char    *name;
    uint32_t handle;
    struct waitable *next_named;
    uint32_t signal_tid;           /* sob g_mu: TID do guest do último sinal (RE5_PROFILE) */
} waitable;

static re5_mutex g_mu;
static re5_cond g_cv;              /* só criação/retomada de thread (tid, suspend) */
static int g_ready;
static waitable *g_named;
static uint64_t g_idle_wakeups;    /* sob g_mu: acordou numa espera e nada estava pronto */
static uint64_t g_all_skipped;     /* sob g_mu: sinais que não acordaram um WaitAll ainda incompleto */

/* Os objetos de um WaitAll que dorme. Vive na pilha de quem espera, que só sai depois de se desinscrever
 * sob g_mu; quem sinaliza o lê sob g_mu. */
typedef struct wait_set { waitable **w; uint32_t n, tid; } wait_set;
static int ready(const waitable *w, uint32_t tid);

uint64_t re5_k32_idle_wakeups(void) { return __atomic_load_n(&g_idle_wakeups, __ATOMIC_RELAXED); }

/* RE5_WAITALL_LAZY=1: só o sinal que completa o conjunto acorda quem está num WaitAll. Padrão (0): todo sinal
 * acorda. A principal do jogo espera até 7 workers assim, e é acordada a cada um que termina só para ver que
 * faltam outros e dormir de novo. Desligado porque, medido no PC (test_job_system, 24/12/2026, 4 rodadas), poupa
 * esses despertares mas o lote de modo fixo demora 15-30% mais: acordada cedo, a principal já está de pé quando o
 * último termina. Pode valer pela bateria; só com medida no aparelho.
 * Nenhum sinal se perde: quem sinaliza grava o estado do objeto ANTES de entrar em g_mu e confere o conjunto
 * dentro dele. Dos sinais que completam o conjunto, o último a entrar em g_mu vê o estado de todos os outros. */
static int waitall_lazy(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RE5_WAITALL_LAZY");
        on = e && *e == '1';
        if (on) RE5_INFO("kernel32", "RE5_WAITALL_LAZY=1: só o sinal que completa o WaitAll acorda quem espera");
    }
    return on;
}

static int set_ready(const wait_set *s)
{
    for (uint32_t i = 0; i < s->n; i++)
        if (!ready(s->w[i], s->tid)) return 0;
    return 1;
}

/* Sob g_mu: o estado de `w` mudou; quem o espera reavalia. Junta todos os inscritos em `wl` (não só
 * um: um acordado pode estar num WaitAll que ainda não fecha, ou pegar outro objeto do WaitAny, e o
 * sinal não pode se perder); quem chamou os acorda com wake_fire depois de soltar g_mu. Lista cheia:
 * o excedente é acordado aqui mesmo, sob g_mu (correto, só mais lento). */
static void wake_waiters(waitable *w, wake_list *wl)
{
    w->signal_tid = cur_tid();   /* SetEvent, ReleaseMutex/Semaphore, fim de thread: quem sinalizou */
    for (k32_wnode *n = w->waiters; n; n = n->next) {
        if (n->all && !set_ready(n->all)) { g_all_skipped++; continue; }
        if (wl->n < WAKE_MAX) wl->w[wl->n++] = n->who;
        else wake_one(n->who);
    }
}

static void ensure_init(void)
{
    if (!g_ready) {
        re5_mutex_init(&g_mu);
        re5_cond_init(&g_cv);
        g_ready = 1;
    }
}

static void destroy_waitable(void *p)
{
    waitable *w = p;
    re5_mutex_lock(&g_mu);
    for (waitable **pp = &g_named; *pp; pp = &(*pp)->next_named) {
        if (*pp == w) { *pp = w->next_named; break; }
    }
    re5_mutex_unlock(&g_mu);
    free(w->name);
    free(w);
}

/* Cria (ou abre, se o nome já existe) um objeto. *existed = 1 no segundo caso. */
static uint32_t create_waitable(re5_handle_type type, uint32_t name_va, waitable **out, int *existed)
{
    ensure_init();
    const char *name = re5_gstr(name_va);
    *existed = 0;
    if (name && *name) {
        re5_mutex_lock(&g_mu);
        for (waitable *w = g_named; w; w = w->next_named) {
            if (strcmp(w->name, name) == 0) {
                re5_mutex_unlock(&g_mu);
                if (w->type != type) return 0;
                *existed = 1;
                *out = w;
                return re5_handle_dup(w->handle);
            }
        }
        re5_mutex_unlock(&g_mu);
    }
    waitable *w = calloc(1, sizeof *w);
    if (!w) return 0;
    w->type = type;
    w->handle = re5_handle_new(type, w, destroy_waitable);
    if (name && *name) {
        w->name = strdup(name);
        re5_mutex_lock(&g_mu);
        w->next_named = g_named;
        g_named = w;
        re5_mutex_unlock(&g_mu);
    }
    *out = w;
    return w->handle;
}

static waitable *get_waitable(uint32_t h, re5_handle_type type)
{
    waitable *w = re5_handle_get(h, type);
    if (!w) re5_set_last_error(K32_ERROR_INVALID_HANDLE);
    return w;
}

static void k_CreateEventA(CPU *c)
{
    waitable *w;
    int existed;
    c->eax = create_waitable(RE5_H_EVENT, re5_arg(c, 3), &w, &existed);
    if (!c->eax) { re5_set_last_error(K32_ERROR_INVALID_HANDLE); return; }
    if (!existed) {
        w->manual = re5_arg(c, 1) != 0;
        w->signaled = re5_arg(c, 2) != 0;
    }
    re5_set_last_error(existed ? K32_ERROR_ALREADY_EXISTS : K32_ERROR_SUCCESS);
}

/* No Windows, SetEvent/ResetEvent/WaitFor* são barreiras completas para a memória do jogo, e o código dele
 * conta com isso: ResetEvent(e); if (fila vazia) WaitFor(e). No ARM uma escrita seq_cst (stlr) NÃO impede que
 * uma leitura comum posterior passe à frente dela: a thread lia "fila vazia", a outra enfileirava e sinalizava,
 * e só então o zero ficava visível, apagando o sinal - espera sem fim (0.2.2 no A54, 2026-12-22). No x86 a
 * mesma escrita é um xchg, barreira completa, e o erro não aparece. Com g_mu (antes) a ordem vinha do lock. */
static inline void guest_barrier(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

/* Endereços de retorno do despachante de jobs do jogo (0x00427450); ver job_signal. */
#define JOB_SITE_SETEVENT 0x004274FEu
#define JOB_SITE_WAITALL  0x0042755Bu

/* SetEvent: o estado é atômico; g_mu só entra se alguém está inscrito esperando. Sem sinal perdido:
 * quem espera se inscreve (waiters, seq_cst, sob g_mu) e só então confere o estado de novo antes de
 * dormir; aqui o estado é gravado (seq_cst) antes de ler waiters. Um dos dois vê o outro. */
int k32_event_signal(uint32_t h)
{
    waitable *w = get_waitable(h, RE5_H_EVENT);
    if (!w) return 0;
    __atomic_store_n(&w->signal_tid, cur_tid(), __ATOMIC_RELAXED);
    __atomic_store_n(&w->signaled, 1, __ATOMIC_SEQ_CST);
    guest_barrier();
    if (!__atomic_load_n(&w->waiters, __ATOMIC_SEQ_CST)) return 1;
    wake_list wl;
    wl.n = 0;
    re5_mutex_lock(&g_mu);
    wake_waiters(w, &wl);
    re5_mutex_unlock(&g_mu);
    wake_fire(&wl);
    return 1;
}

static int job_signal(CPU *c);

static void k_SetEvent(CPU *c)
{
    if (k32_r32(c->esp) == JOB_SITE_SETEVENT && job_signal(c)) { c->eax = 1; return; }
    c->eax = (uint32_t)k32_event_signal(re5_arg(c, 0));
}

static void k_ResetEvent(CPU *c)
{
    waitable *w = get_waitable(re5_arg(c, 0), RE5_H_EVENT);
    c->eax = 0;
    if (!w) return;
    __atomic_store_n(&w->signaled, 0, __ATOMIC_SEQ_CST);   /* sem g_mu: ninguém precisa ser acordado */
    guest_barrier();                                       /* antes de o jogo olhar a fila dele */
    c->eax = 1;
}

static void k_CreateMutexA(CPU *c)
{
    waitable *w;
    int existed;
    c->eax = create_waitable(RE5_H_MUTEX, re5_arg(c, 2), &w, &existed);
    if (!c->eax) { re5_set_last_error(K32_ERROR_INVALID_HANDLE); return; }
    if (!existed && re5_arg(c, 1)) {
        w->owner = cur_tid();
        w->recursion = 1;
    }
    re5_set_last_error(existed ? K32_ERROR_ALREADY_EXISTS : K32_ERROR_SUCCESS);
}

static void k_ReleaseMutex(CPU *c)
{
    waitable *w = get_waitable(re5_arg(c, 0), RE5_H_MUTEX);
    c->eax = 0;
    if (!w) return;
    re5_mutex_lock(&g_mu);
    if (w->owner != cur_tid() || !w->recursion) {
        re5_mutex_unlock(&g_mu);
        re5_set_last_error(K32_ERROR_NOT_OWNER);
        return;
    }
    wake_list wl;
    wl.n = 0;
    if (--w->recursion == 0) {
        w->owner = 0;
        wake_waiters(w, &wl);
    }
    re5_mutex_unlock(&g_mu);
    wake_fire(&wl);
    c->eax = 1;
}

static void k_CreateSemaphoreA(CPU *c)
{
    waitable *w;
    int existed;
    int32_t initial = (int32_t)re5_arg(c, 1), max = (int32_t)re5_arg(c, 2);
    if (max <= 0 || initial < 0 || initial > max) {
        re5_set_last_error(K32_ERROR_INVALID_PARAMETER);
        c->eax = 0;
        return;
    }
    c->eax = create_waitable(RE5_H_SEMAPHORE, re5_arg(c, 3), &w, &existed);
    if (!c->eax) { re5_set_last_error(K32_ERROR_INVALID_HANDLE); return; }
    if (!existed) {
        w->count = initial;
        w->max = max;
    }
    re5_set_last_error(existed ? K32_ERROR_ALREADY_EXISTS : K32_ERROR_SUCCESS);
}

static void k_ReleaseSemaphore(CPU *c)
{
    waitable *w = get_waitable(re5_arg(c, 0), RE5_H_SEMAPHORE);
    int32_t n = (int32_t)re5_arg(c, 1);
    uint32_t prev_va = re5_arg(c, 2);
    c->eax = 0;
    if (!w) return;
    re5_mutex_lock(&g_mu);
    if (n <= 0 || w->count + n > w->max) {
        re5_mutex_unlock(&g_mu);
        re5_set_last_error(K32_ERROR_TOO_MANY_POSTS);
        return;
    }
    if (prev_va) k32_w32(prev_va, (uint32_t)w->count);
    w->count += n;
    wake_list wl;
    wl.n = 0;
    wake_waiters(w, &wl);
    re5_mutex_unlock(&g_mu);
    wake_fire(&wl);
    c->eax = 1;
}

/* Sob g_mu. 1 se o objeto pode ser adquirido agora pela thread `tid`. O estado do evento é atômico
 * (SetEvent/ResetEvent e a espera só de eventos não pegam g_mu). */
static int ready(const waitable *w, uint32_t tid)
{
    switch (w->type) {
    case RE5_H_EVENT: return __atomic_load_n(&w->signaled, __ATOMIC_SEQ_CST) != 0;
    case RE5_H_THREAD: return w->signaled;
    case RE5_H_MUTEX: return !w->owner || w->owner == tid;
    case RE5_H_SEMAPHORE: return w->count > 0;
    default: return 0;
    }
}

/* Pega o objeto. Só o evento automático pode falhar: outra thread (espera sem g_mu) o consumiu
 * entre o ready() e aqui; troca atômica, então um só leva. 1 = pegou. */
static int acquire(waitable *w, uint32_t tid)
{
    switch (w->type) {
    case RE5_H_EVENT:
        if (w->manual) return __atomic_load_n(&w->signaled, __ATOMIC_SEQ_CST) != 0;
        return __atomic_exchange_n(&w->signaled, 0, __ATOMIC_SEQ_CST) != 0;
    case RE5_H_MUTEX: w->owner = tid; w->recursion++; return 1;
    case RE5_H_SEMAPHORE: w->count--; return 1;
    default: return 1;
    }
}

/* Sob g_mu: desfaz um acquire (WaitAll em que um objeto escapou depois de outros pegos). */
static void unacquire(waitable *w, wake_list *wl)
{
    switch (w->type) {
    case RE5_H_EVENT:
        if (!w->manual) __atomic_store_n(&w->signaled, 1, __ATOMIC_SEQ_CST);
        break;
    case RE5_H_MUTEX:
        if (--w->recursion == 0) w->owner = 0;
        break;
    case RE5_H_SEMAPHORE: w->count++; break;
    default: return;
    }
    wake_waiters(w, wl);
}

/* Sem g_mu: tenta pegar um evento (o caminho rápido da espera só de eventos). */
static int event_try(waitable *w)
{
    if (w->manual) return __atomic_load_n(&w->signaled, __ATOMIC_SEQ_CST) != 0;
    int one = 1;
    return __atomic_compare_exchange_n(&w->signaled, &one, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED);
}

static uint64_t now_ms(void)
{
#if defined(RE5_HOST_WINDOWS)
    return GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
#endif
}

#define MAX_WAIT 64u

/* RE5_WAIT_SPIN_US=<µs> (0 = desligado; teto 1000; padrão 200 no Windows x64 e 0 nos outros, onde girar
 * custa bateria e não foi medido): antes de dormir num WaitFor*, gira esse
 * tempo olhando os objetos. Motivo (RE5_PROFILE de todas as threads, 2026-12-19): a thread principal
 * passa ~32% do tempo esperando os 7 workers do job system (g004278D0), que rodam só 3-16% cada; em
 * pelo menos metade da espera nenhum worker está rodando - o tempo é de acordar threads (SetEvent ->
 * worker acorda -> trabalha -> SetEvent -> principal acorda), não de trabalho. Girando, quem espera
 * um job curto não dorme, e o acordar sai do caminho. Custa CPU de um núcleo durante o giro.
 * A/B do usuário (2026-12-19, pc-zb, RTX): fixo 168,5 -> 176,7 (50 µs) -> 178,4 (200 µs); variável
 * 800x600 274/218 -> 270/230 -> 275/232,9. */
#if defined(RE5_HOST_WINDOWS) && (defined(__x86_64__) || defined(_M_X64))
#define WAIT_SPIN_DEFAULT_US 200
#else
#define WAIT_SPIN_DEFAULT_US 0
#endif
static uint32_t wait_spin_us(void)
{
    static int64_t v = -1;
    if (v < 0) {
        const char *e = getenv("RE5_WAIT_SPIN_US");
        int64_t x = e && *e ? (int64_t)strtoul(e, NULL, 10) : WAIT_SPIN_DEFAULT_US;
        if (x > 1000) x = 1000;
        if (x) RE5_INFO("kernel32", "RE5_WAIT_SPIN_US=%lld: WaitFor* gira antes de dormir", (long long)x);
        v = x;
    }
    return (uint32_t)v;
}

/* Sem g_mu: olhada otimista (leitura atômica). Só decide quando parar de girar; quem adquire de
 * verdade é o caminho de sempre, sob g_mu, que confere ready() de novo. */
static int peek_ready(waitable *w, uint32_t tid)
{
    switch (w->type) {
    case RE5_H_EVENT:
    case RE5_H_THREAD: return __atomic_load_n(&w->signaled, __ATOMIC_RELAXED) != 0;
    case RE5_H_MUTEX: {
        uint32_t o = __atomic_load_n(&w->owner, __ATOMIC_RELAXED);
        return !o || o == tid;
    }
    case RE5_H_SEMAPHORE: return __atomic_load_n(&w->count, __ATOMIC_RELAXED) > 0;
    default: return 0;
    }
}

/* Gira até `us` µs ou até os objetos parecerem prontos (todos, com `all`; algum, sem). */
static void spin_before_wait(waitable **w, uint32_t n, int all, uint32_t tid, uint32_t us)
{
    uint64_t end = re5_stat_now_ns() + (uint64_t)us * 1000u;
    for (;;) {
        uint32_t ok = 0;
        for (uint32_t i = 0; i < n; i++) ok += (uint32_t)peek_ready(w[i], tid);
        if (all ? ok == n : ok > 0) return;
        for (int k = 0; k < 32; k++) cs_pause();
        if (re5_stat_now_ns() >= end) return;
    }
}

static uint32_t wait_objects(uint32_t n, const uint32_t *handles, int all, uint32_t ms)
{
    ensure_init();
    if (!n || n > MAX_WAIT) { re5_set_last_error(K32_ERROR_INVALID_PARAMETER); return K32_WAIT_FAILED; }
    waitable *w[MAX_WAIT];
    for (uint32_t i = 0; i < n; i++) {
        w[i] = re5_handle_get(handles[i], RE5_H_ANY);
        re5_handle_type t = re5_handle_type_of(handles[i]);
        if (!w[i] || (t != RE5_H_EVENT && t != RE5_H_MUTEX && t != RE5_H_SEMAPHORE && t != RE5_H_THREAD)) {
            re5_set_last_error(K32_ERROR_INVALID_HANDLE);
            return K32_WAIT_FAILED;
        }
    }
    uint32_t tid = cur_tid(), result = K32_WAIT_TIMEOUT;
    /* Caminho rápido sem g_mu: só eventos e basta um (WaitForSingleObject num evento, WaitAny). É o
     * caso do job system já sinalizado; o WaitAll precisa pegar todos de uma vez e fica no g_mu. */
    int only_events = 1;
    for (uint32_t i = 0; i < n && only_events; i++) only_events = w[i]->type == RE5_H_EVENT;
    if (only_events && (!all || n == 1)) {
        guest_barrier();
        for (uint32_t i = 0; i < n; i++)
            if (event_try(w[i])) { guest_barrier(); return K32_WAIT_OBJECT_0 + i; }
        if (!ms) { guest_barrier(); return K32_WAIT_TIMEOUT; }
    }
    uint64_t deadline = ms == K32_INFINITE_MS ? 0 : now_ms() + ms;
    int pump = re5_thread_has_pump();
    k32_waiter *me = my_parker();
    k32_wnode nodes[MAX_WAIT];
    wake_list wl;
    wl.n = 0;
    wait_set set = {w, n, tid};
    wait_set *setp = all && n > 1 && waitall_lazy() ? &set : NULL;
    int enrolled = 0, woke = 0;
    re5_thread *self = re5_thread_current();
    uint32_t spin = ms ? wait_spin_us() : 0;
    RE5_BLOCKING_BEGIN();
    if (ms && ms != K32_INFINITE_MS && re5_k32_background()) {   /* espera com prazo em laço: para até a janela voltar */
        k32_background_park();
        deadline = now_ms() + ms;
    }
    if (spin) spin_before_wait(w, n, all, tid, spin);   /* sem o lock do guest (BLOCKING) e sem g_mu */
    re5_mutex_lock(&g_mu);
    for (;;) {
        if (all) {
            uint32_t ok = 0;
            for (uint32_t i = 0; i < n; i++) ok += (uint32_t)ready(w[i], tid);
            if (ok == n) {
                uint32_t got = 0;
                while (got < n && acquire(w[got], tid)) got++;
                if (got == n) {
                    result = K32_WAIT_OBJECT_0;
                    break;
                }
                /* Um evento automático escapou (pego sem g_mu por outra thread): devolve os já pegos e
                 * tenta de novo. Raro; quem foi acordado pela devolução confere de novo também. */
                for (uint32_t j = 0; j < got; j++) unacquire(w[j], &wl);
                continue;
            }
        } else {
            uint32_t i = 0;
            while (i < n && !(ready(w[i], tid) && acquire(w[i], tid))) i++;
            if (i < n) {
                result = K32_WAIT_OBJECT_0 + i;
                break;
            }
        }
        if (woke) g_idle_wakeups++;   /* acordou e nada estava pronto */
        uint32_t left = K32_INFINITE_MS;
        if (ms != K32_INFINITE_MS) {
            uint64_t now = now_ms();
            if (now >= deadline) break;
            left = (uint32_t)(deadline - now);
        }
        if (!enrolled) {   /* só quem vai dormir se inscreve; o caminho rápido não paga */
            for (uint32_t i = 0; i < n; i++) {
                nodes[i].who = me;
                nodes[i].all = setp;
                nodes[i].next = w[i]->waiters;
                __atomic_store_n(&w[i]->waiters, &nodes[i], __ATOMIC_SEQ_CST);
            }
            enrolled = 1;
            continue;   /* inscrito: confere o estado de novo antes de dormir (SetEvent sem g_mu) */
        }
        if (self) {   /* RE5_PROFILE: o que esta thread espera e quem costuma sinalizá-lo */
            self->wait_n = n;
            self->wait_sig = w[0]->signal_tid;
            self->wait_h = handles[0];
        }
        if (pump && left > PUMP_SLICE_MS) left = PUMP_SLICE_MS;
        /* Um despertar a repassar pode ter chegado desde o último wake_kids: não dorme com ele na mão. */
        for (int i = 0; i < 2; i++) {
            k32_waiter *k = __atomic_exchange_n(&me->kid[i], NULL, __ATOMIC_ACQ_REL);
            if (k) wake_one(k);
        }
        /* state = 0 sob g_mu: um sinal dado daqui em diante passa pela coleta (sob g_mu) e põe 1. */
        __atomic_store_n(&me->state, 0u, __ATOMIC_SEQ_CST);
        re5_mutex_unlock(&g_mu);
        wake_fire(&wl);   /* devoluções do WaitAll, fora do g_mu */
        re5_addr_wait(&me->state, 0u, left);
        woke = __atomic_load_n(&me->state, __ATOMIC_ACQUIRE) != 0;
        wake_kids(me);
        if (pump) re5_thread_pump();   /* a thread da janela trata as mensagens do Windows durante a espera */
        re5_mutex_lock(&g_mu);
    }
    if (enrolled) {
        for (uint32_t i = 0; i < n; i++) {
            for (k32_wnode **pp = &w[i]->waiters; *pp; pp = &(*pp)->next) {
                if (*pp == &nodes[i]) { __atomic_store_n(pp, nodes[i].next, __ATOMIC_SEQ_CST); break; }
            }
        }
    }
    if (self) self->wait_h = 0;
    re5_mutex_unlock(&g_mu);
    wake_fire(&wl);
    if (enrolled) wake_kids(me);   /* desinscrita sob g_mu: ninguém mais lhe dá despertar a repassar */
    RE5_BLOCKING_END();
    return result;
}

/* ---- job system do jogo ----
 *
 * 0x00427450 divide um lote de jobs entre a thread principal e até 7 workers (0x00427870). Para cada worker
 * ligado faz ResetEvent(terminei) + SetEvent(comece); roda a parte dela (0x004275C0) e espera todos com
 * WaitForMultipleObjects(terminei, WaitAll, INFINITE). No A54 a cena pesada gastava 13,5% da CPU ativa da
 * principal nesses SetEvent (uma chamada ao sistema por worker) e ~29% do tempo dela na espera do fim.
 *
 * Do objeto (0x012340A4), lido no x86:
 *   +0x80 número de jobs   +0x84 cursor (modos 4-7)   +0x88 modo   +0x8C participantes (com a principal)
 *   +0x10098 + 0x28*k: participante k (0 = principal): +8 comece, +0xC terminei, +0x14 índice, bit 0 de +0x20 ligado
 * Modos 0-3: o job i é do participante i % participantes. Modos 4-7: cada um pega o próximo pelo cursor
 * (InterlockedIncrement) até passar do número de jobs.
 *
 * O que o jogo faz continua igual (os mesmos jobs, nas mesmas threads possíveis). Muda quem é acordado:
 *   1. o último SetEvent do lote acorda todos de uma vez, com um g_mu só;
 *   2. quem não tem como receber job não é acordado (modos 4-7: jobs - 1 workers bastam; modos 0-3: índice
 *      além do último job). O evento dele fica sinalizado, então nada se perde se ele for preciso;
 *   3. na espera, worker que nem começou quando já não há job para ele é dispensado: a principal toma de
 *      volta o sinal "comece" com a mesma troca atômica que o worker usaria. Ou ela pega, e o worker não
 *      começa, ou o worker já pegou, e ela o espera como sempre.
 * Se o jogo aumentar o número de jobs no meio do lote, a espera vê o cursor atrás e acorda quem ficou de fora.
 *
 * RE5_JOB_WAKE=0 volta ao jeito antigo; =1 só o item 1; =2 (padrão) tudo.
 * RE5_JOB_FAN=<n>: a principal acorda só n threads e cada worker que acorda acorda até outros dois (árvore,
 * wake_kids). Menos chamadas ao sistema na principal, mas a latência soma a cada nível: no PC (test_job_system,
 * 24/12/2026) a árvore perdeu ou empatou em todo tamanho de lote. Padrão 8 = a principal acorda todos. */
#define JOB_OBJ_PTR  0x012340A4u
#define JOB_COUNT    0x80u
#define JOB_CURSOR   0x84u
#define JOB_MODE     0x88u
#define JOB_NTHREADS 0x8Cu
#define JOB_PART(o, k) ((o) + 0x10098u + 0x28u * (k))
#define JOB_PART_GO    0x08u
#define JOB_PART_DONE  0x0Cu
#define JOB_PART_INDEX 0x14u
#define JOB_PART_ON    0x20u
#define JOB_MAX        8u

static uint32_t g_job_fan = 8;
static struct {
    uint64_t batches, parts, woken, direct, dropped, late;
    uint32_t tid, obj, mask;   /* quem despachou o lote corrente, de que objeto e que participantes acordou */
} g_job;                  /* só a thread que despacha escreve (o objeto do jogo não é reentrante) */

static int job_wake_mode(void)
{
    static int mode = -1;
    if (mode < 0) {
        const char *e = getenv("RE5_JOB_WAKE"), *f = getenv("RE5_JOB_FAN");
        int m = e && *e ? atoi(e) : 0;   /* 0.3: desligado (sem ganho no A54) */
        if (f && *f) g_job_fan = (uint32_t)strtoul(f, NULL, 10);
        if (g_job_fan < 1) g_job_fan = 1;
        if (g_job_fan > JOB_MAX) g_job_fan = JOB_MAX;
        m = m < 0 ? 0 : m > 2 ? 2 : m;
        RE5_INFO("kernel32", "job system: %s (RE5_JOB_WAKE=%d, RE5_JOB_FAN=%u)",
                 m == 0 ? "um despertar por SetEvent" : m == 1 ? "acorda o lote inteiro de uma vez" : "acorda só quem tem job",
                 m, g_job_fan);
        mode = m;
    }
    return mode;
}

void re5_k32_job_stats(uint64_t out[6])
{
    out[0] = g_job.batches;
    out[1] = g_job.parts;
    out[2] = g_job.woken;
    out[3] = g_job.direct;
    out[4] = g_job.dropped;
    out[5] = g_job.late;
}

/* O participante k ainda pode receber algum job? `slots`: quantos workers cabem (modos 4-7). */
static int job_has_work(uint32_t obj, uint32_t mode, uint32_t count, uint32_t k, uint32_t *slots)
{
    if (mode > 7) return 1;   /* o jogo não usa: não decide nada por ele */
    if (mode < 4) return k32_r32(JOB_PART(obj, k) + JOB_PART_INDEX) < count;
    if (!*slots) return 0;
    --*slots;
    return 1;
}

/* Sob g_mu: junta em `l` quem espera o "comece" de `w`, sem repetir. */
static uint32_t job_collect(waitable *w, k32_waiter **l, uint32_t m)
{
    for (k32_wnode *n = w->waiters; n && m < WAKE_MAX; n = n->next) {
        uint32_t i = 0;
        while (i < m && l[i] != n->who) i++;
        if (i == m) l[m++] = n->who;
    }
    return m;
}

/* Acorda os participantes de `mask`: os primeiros g_job_fan daqui, os outros em árvore pelos já acordados.
 * O sinal "comece" de cada um já está dado. Por que nenhum despertar se perde: `kid` só é gravado em quem está
 * inscrito, sob g_mu; e quem está inscrito sempre passa de novo por g_mu antes de dormir ou de sair, e nos dois
 * casos repassa o que tiver. Quem ainda não dormia nem entra na lista: vê o próprio evento sinalizado. */
static void job_wake(uint32_t obj, uint32_t mask)
{
    k32_waiter *l[WAKE_MAX], *now[WAKE_MAX];
    uint32_t m = 0, nn = 0, tid = cur_tid();
    re5_mutex_lock(&g_mu);
    for (uint32_t k = 1; k < JOB_MAX; k++) {
        if (!(mask & (1u << k))) continue;
        waitable *w = re5_handle_get(k32_r32(JOB_PART(obj, k) + JOB_PART_GO), RE5_H_EVENT);
        if (!w) continue;
        w->signal_tid = tid;
        m = job_collect(w, l, m);
    }
    for (uint32_t i = 0; i < m; i++) {
        if (i >= g_job_fan) {
            k32_waiter **slot = &l[(i - g_job_fan) / 2u]->kid[(i - g_job_fan) & 1u];
            if (!__atomic_load_n(slot, __ATOMIC_ACQUIRE)) {
                __atomic_store_n(slot, l[i], __ATOMIC_RELEASE);
                continue;
            }
        }
        now[nn++] = l[i];
    }
    re5_mutex_unlock(&g_mu);
    for (uint32_t i = 0; i < nn; i++) wake_one(now[i]);
    g_job.woken += m;
    g_job.direct += nn;
}

/* SetEvent(comece) chamado de 0x004274F8. 0 = não é o que se espera ali: segue o caminho comum. */
static int job_signal(CPU *c)
{
    int opt = job_wake_mode();
    if (!opt) return 0;
    uint32_t obj = c->esi, k = c->ebp, n;
    if (!obj || k32_r32(JOB_OBJ_PTR) != obj) return 0;
    n = k32_r32(obj + JOB_NTHREADS);
    if (n < 2 || n > JOB_MAX || !k || k >= n || c->edi != JOB_PART(obj, k) + JOB_PART_DONE ||
        k32_r32(JOB_PART(obj, k) + JOB_PART_GO) != re5_arg(c, 0))
        return 0;
    waitable *w = re5_handle_get(re5_arg(c, 0), RE5_H_EVENT);
    if (!w || w->manual) return 0;
    __atomic_store_n(&w->signaled, 1, __ATOMIC_SEQ_CST);
    guest_barrier();
    g_job.tid = tid_of(c);
    g_job.obj = obj;
    g_job.mask = 0;   /* se o "último" que se espera abaixo não vier, a espera acorda todos (job_drop_idle) */
    for (uint32_t j = k + 1; j < n; j++)
        if (rd8(JOB_PART(obj, j) + JOB_PART_ON) & 1u) return 1;   /* o último do lote acorda todos */
    uint32_t count = k32_r32(obj + JOB_COUNT), mode = k32_r32(obj + JOB_MODE), slots = count ? count - 1 : 0;
    uint32_t mask = 0, parts = 0;
    for (uint32_t j = 1; j < n; j++) {
        if (!(rd8(JOB_PART(obj, j) + JOB_PART_ON) & 1u)) continue;
        parts++;
        if (opt == 1 || job_has_work(obj, mode, count, j, &slots)) mask |= 1u << j;
    }
    g_job.mask = mask;
    g_job.batches++;
    g_job.parts += parts;
    if (mask) job_wake(obj, mask);
    if (g_job.batches == 2000u || g_job.batches == 200000u)
        RE5_INFO("kernel32", "job system em uso: %llu lotes, por lote %.2f workers do jogo, %.2f acordados "
                 "(%.2f pela principal), %.2f dispensados sem começar; %llu despertares à toa evitados no WaitAll",
                 (unsigned long long)g_job.batches, (double)g_job.parts / (double)g_job.batches,
                 (double)g_job.woken / (double)g_job.batches, (double)g_job.direct / (double)g_job.batches,
                 (double)g_job.dropped / (double)g_job.batches,
                 (unsigned long long)__atomic_load_n(&g_all_skipped, __ATOMIC_RELAXED));
    return 1;
}

/* WaitForMultipleObjects(terminei[], WaitAll, INFINITE) chamado de 0x00427555, com a parte da principal já
 * feita: dispensa quem não começou e já não tem job, e tira de `h` os "terminei" deles. Devolve quantos sobram. */
static uint32_t job_drop_idle(CPU *c, uint32_t n, uint32_t *h)
{
    if (!job_wake_mode() || !g_job.obj || g_job.tid != tid_of(c)) return n;
    int drop = job_wake_mode() == 2;
    uint32_t obj = g_job.obj, mode = k32_r32(obj + JOB_MODE), count = k32_r32(obj + JOB_COUNT);
    guest_barrier();
    int drained = (int32_t)k32_r32(obj + JOB_CURSOR) >= (int32_t)count;
    uint32_t left = 0, late = 0, woken = g_job.mask;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = 1;
        while (k < JOB_MAX && k32_r32(JOB_PART(obj, k) + JOB_PART_DONE) != h[i]) k++;
        if (k < JOB_MAX) {
            waitable *go = re5_handle_get(k32_r32(JOB_PART(obj, k) + JOB_PART_GO), RE5_H_EVENT);
            int idle = !drop || mode > 7 ? 0 : mode < 4 ? k32_r32(JOB_PART(obj, k) + JOB_PART_INDEX) >= count : drained;
            if (go && !go->manual && idle && event_try(go)) {
                g_job.dropped++;
                continue;
            }
            if (go && !(woken & (1u << k)) && peek_ready(go, 0)) late |= 1u << k;   /* deixado de fora, mas há (ou pode haver) job para ele */
        }
        h[left++] = h[i];
    }
    if (late) {
        g_job.late++;
        job_wake(obj, late);
    }
    g_job.obj = 0;
    return left;
}

static void k_WaitForSingleObject(CPU *c)
{
    uint32_t h = re5_arg(c, 0);
    c->eax = wait_objects(1, &h, 0, re5_arg(c, 1));
}

static void k_WaitForMultipleObjects(CPU *c)
{
    uint32_t n = re5_arg(c, 0), arr = re5_arg(c, 1), handles[MAX_WAIT];
    if (!n || n > MAX_WAIT) { re5_set_last_error(K32_ERROR_INVALID_PARAMETER); c->eax = K32_WAIT_FAILED; return; }
    for (uint32_t i = 0; i < n; i++) handles[i] = k32_r32(arr + 4 * i);
    if (k32_r32(c->esp) == JOB_SITE_WAITALL && re5_arg(c, 2) && re5_arg(c, 3) == K32_INFINITE_MS) {
        n = job_drop_idle(c, n, handles);
        if (!n) { guest_barrier(); c->eax = K32_WAIT_OBJECT_0; return; }
    }
    c->eax = wait_objects(n, handles, re5_arg(c, 2) != 0, re5_arg(c, 3));
}

/* ---- threads do guest ----
 *
 * Cada CreateThread vira uma thread do host com CPU, pilha e TEB próprios no
 * guest (re5_thread_attach). O objeto de espera é sinalizado quando a função
 * da thread retorna. A thread guarda uma referência ao próprio HANDLE para o
 * objeto sobreviver a um CloseHandle feito pelo jogo logo depois de criá-la. */

#define K32_CREATE_SUSPENDED 0x00000004u
#define K32_STILL_ACTIVE     259u
#define K32_DEFAULT_STACK    (2u << 20)   /* SizeOfStackReserve do re5dx9.exe */
#define HOST_THREAD_STACK    ((size_t)64 << 20)

static void guest_thread_main(void *p)
{
    waitable *w = p;
    re5_thread *t = re5_thread_attach(w->stack);
    if (!t) re5_fatal("kernel32", "CreateThread: sem memória do guest para pilha/TEB");
    /* "g<função inicial>": o thread_cpu.py e o RE5_PROFILE_THREAD dizem qual thread do jogo é. */
    t->start_va = w->start;
    char name[16];
    snprintf(name, sizeof name, "g%08X", w->start);
    re5_thread_set_host_name(name);
    re5_mutex_lock(&g_mu);
    w->tid = t->tid;
    w->thr = t;
    re5_cond_broadcast(&g_cv);
    while (w->suspend > 0) re5_cond_wait_ms(&g_cv, &g_mu, K32_INFINITE_MS);
    w->running = 1;
    re5_mutex_unlock(&g_mu);

    re5_guest_lock();
    uint32_t code = re5_guest_call(t, w->start, 1, &w->param);
    re5_guest_unlock();
    RE5_DEBUG("kernel32", "thread 0x%X (início 0x%08X) terminou com %u", t->tid, w->start, code);

    wake_list wl;
    wl.n = 0;
    re5_mutex_lock(&g_mu);
    w->exit_code = code;
    w->signaled = 1;
    wake_waiters(w, &wl);
    re5_mutex_unlock(&g_mu);
    wake_fire(&wl);
    uint32_t h = w->handle;
    re5_thread_detach();
    re5_handle_close(h);   /* a referência da própria thread */
}

static void k_CreateThread(CPU *c)
{
    ensure_init();
    uint32_t stack = re5_arg(c, 1), start = re5_arg(c, 2), param = re5_arg(c, 3), flags = re5_arg(c, 4);
    uint32_t tid_va = re5_arg(c, 5);
    waitable *w = calloc(1, sizeof *w);
    if (!w) { re5_set_last_error(K32_ERROR_NOT_ENOUGH_MEMORY); c->eax = 0; return; }
    w->type = RE5_H_THREAD;
    w->start = start;
    w->param = param;
    w->stack = stack ? (stack < (256u << 10) ? (256u << 10) : stack) : K32_DEFAULT_STACK;
    w->suspend = (flags & K32_CREATE_SUSPENDED) ? 1 : 0;
    w->handle = re5_handle_new(RE5_H_THREAD, w, destroy_waitable);
    re5_handle_dup(w->handle);   /* referência da thread */
    if (re5_host_thread_start(guest_thread_main, w, HOST_THREAD_STACK) != 0) {
        re5_handle_close(w->handle);
        re5_handle_close(w->handle);
        re5_set_last_error(K32_ERROR_NOT_ENOUGH_MEMORY);
        c->eax = 0;
        return;
    }
    /* O TID só existe depois do attach na thread nova (que não precisa do lock do guest). */
    re5_mutex_lock(&g_mu);
    while (!w->tid) re5_cond_wait_ms(&g_cv, &g_mu, K32_INFINITE_MS);
    uint32_t tid = w->tid;
    re5_mutex_unlock(&g_mu);
    if (tid_va) k32_w32(tid_va, tid);
    RE5_DEBUG("kernel32", "CreateThread(início 0x%08X, param 0x%08X, flags 0x%X) -> 0x%X, tid 0x%X", start, param,
              flags, w->handle, tid);
    c->eax = w->handle;
}

/* Antes de começar, a contagem é do objeto (CREATE_SUSPENDED); em execução, a
 * suspensão para a thread no próximo lock do guest (re5_thread_suspend). */
static void k_ResumeThread(CPU *c)
{
    uint32_t h = re5_arg(c, 0);
    if (h == RE5_PSEUDO_THREAD) { c->eax = re5_thread_resume(re5_thread_current()); return; }
    waitable *w = get_waitable(h, RE5_H_THREAD);
    if (!w) { c->eax = 0xFFFFFFFFu; return; }
    re5_mutex_lock(&g_mu);
    if (w->running && !w->signaled) {
        c->eax = re5_thread_resume(w->thr);
    } else {
        c->eax = (uint32_t)w->suspend;
        if (w->suspend > 0 && --w->suspend == 0) re5_cond_broadcast(&g_cv);
    }
    re5_mutex_unlock(&g_mu);
}

static void k_SuspendThread(CPU *c)
{
    uint32_t h = re5_arg(c, 0);
    re5_thread *self = re5_thread_current();
    if (h == RE5_PSEUDO_THREAD) { c->eax = re5_thread_suspend(self); return; }
    waitable *w = get_waitable(h, RE5_H_THREAD);
    if (!w) { c->eax = 0xFFFFFFFFu; return; }
    re5_mutex_lock(&g_mu);
    int running = w->running && !w->signaled;
    re5_thread *t = w->thr;
    if (!running) c->eax = (uint32_t)w->suspend++;
    else if (t != self) c->eax = re5_thread_suspend(t);   /* não bloqueia; t vivo sob g_mu */
    re5_mutex_unlock(&g_mu);
    if (running && t == self) c->eax = re5_thread_suspend(t);   /* para aqui, sem g_mu */
}

static void k_GetExitCodeThread(CPU *c)
{
    waitable *w = get_waitable(re5_arg(c, 0), RE5_H_THREAD);
    c->eax = 0;
    if (!w) return;
    re5_mutex_lock(&g_mu);
    k32_w32(re5_arg(c, 1), w->signaled ? w->exit_code : K32_STILL_ACTIVE);
    re5_mutex_unlock(&g_mu);
    c->eax = 1;
}

/* Prioridade só vale no host com RE5_THREAD_PRIO=1 (re5_thread_apply_priority); afinidade nunca. */
static void k_SetThreadPriority(CPU *c)
{
    uint32_t h = re5_arg(c, 0);
    waitable *w = get_waitable(h, RE5_H_THREAD);
    uint32_t tid = 0;
    if (w) {
        re5_mutex_lock(&g_mu);
        tid = w->tid;
        re5_mutex_unlock(&g_mu);
    } else if (h == RE5_PSEUDO_THREAD) {
        re5_thread *t = re5_thread_current();
        tid = t ? t->tid : 0;
    }
    if (tid) re5_thread_apply_priority(tid, (int)re5_arg(c, 1));
    c->eax = w || h == RE5_PSEUDO_THREAD;
}
static void k_SetThreadIdealProcessor(CPU *c) { c->eax = 0; }

/* ---- APCs de usuário: só as que a própria thread enfileira (ReadFileEx) ---- */

#define MAX_APC 64u
typedef struct { uint32_t fn, a[3]; } apc;
static RE5_THREAD_LOCAL apc t_apc[MAX_APC];
static RE5_THREAD_LOCAL uint32_t t_napc;

void k32_apc_queue(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2)
{
    if (t_napc == MAX_APC) re5_fatal("kernel32", "fila de APC cheia (%u): o jogo não entra em espera alertável", MAX_APC);
    t_apc[t_napc++] = (apc){fn, {a0, a1, a2}};
}

int k32_apc_run(void)
{
    int n = 0;
    re5_thread *t = re5_thread_current();
    while (t_napc) {
        apc a = t_apc[0];
        memmove(&t_apc[0], &t_apc[1], (t_napc - 1) * sizeof t_apc[0]);
        t_napc--;
        re5_guest_call(t, a.fn, 3, a.a);   /* a completion routine pode enfileirar outra */
        n++;
    }
    return n;
}

#define K32_WAIT_IO_COMPLETION 0xC0u

static void k_SleepEx(CPU *c)
{
    uint32_t ms = re5_arg(c, 0), alertable = re5_arg(c, 1);
    if (alertable && k32_apc_run()) { c->eax = K32_WAIT_IO_COMPLETION; return; }
    RE5_BLOCKING_BEGIN();
    k32_background_park();
    if (!ms) {
        re5_host_yield();
    } else if (re5_thread_has_pump()) {   /* em fatias, tratando as mensagens da janela */
        uint64_t end = ms == K32_INFINITE_MS ? UINT64_MAX : now_ms() + ms;
        for (uint64_t now = now_ms(); now < end; now = now_ms()) {
            re5_host_sleep_ms((uint32_t)(end - now < PUMP_SLICE_MS ? end - now : PUMP_SLICE_MS));
            re5_thread_pump();
        }
    } else if (ms == K32_INFINITE_MS) {
        re5_host_sleep_ms(0x7FFFFFFFu);
    } else {
        /* granularidade do Windows (k32_guest_sleep_us): n ms + um tique */
        re5_host_sleep_us(k32_guest_sleep_us(ms));
    }
    RE5_BLOCKING_END();
    c->eax = 0;
}

static const re5_import_def k_defs[] = {
    {"CreateEventA",                          k_CreateEventA,                          16, 0},
    {"CreateMutexA",                          k_CreateMutexA,                          12, 0},
    {"CreateSemaphoreA",                      k_CreateSemaphoreA,                      16, 0},
    {"CreateThread",                          k_CreateThread,                          24, 0},
    {"GetExitCodeThread",                     k_GetExitCodeThread,                      8, 0},
    {"ResumeThread",                          k_ResumeThread,                           4, 0},
    {"SetThreadIdealProcessor",               k_SetThreadIdealProcessor,                8, 0},
    {"SetThreadPriority",                     k_SetThreadPriority,                      8, 0},
    {"SuspendThread",                         k_SuspendThread,                          4, 0},
    {"DeleteCriticalSection",                 k_DeleteCriticalSection,                  4, 0, RE5_THUNK_NOLOCK},
    {"EnterCriticalSection",                  k_EnterCriticalSection,                   4, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"InitializeCriticalSection",             k_InitializeCriticalSection,              4, 0, RE5_THUNK_NOLOCK},
    {"InitializeCriticalSectionAndSpinCount", k_InitializeCriticalSectionAndSpinCount,  8, 0, RE5_THUNK_NOLOCK},
    {"InterlockedDecrement",                  k_InterlockedDecrement,                   4, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"InterlockedExchangeAdd",                k_InterlockedExchangeAdd,                 8, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"InterlockedIncrement",                  k_InterlockedIncrement,                   4, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"LeaveCriticalSection",                  k_LeaveCriticalSection,                   4, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"ReleaseMutex",                          k_ReleaseMutex,                           4, 0, RE5_THUNK_NOLOCK},
    {"ReleaseSemaphore",                      k_ReleaseSemaphore,                      12, 0, RE5_THUNK_NOLOCK},
    {"ResetEvent",                            k_ResetEvent,                             4, 0, RE5_THUNK_NOLOCK},
    {"SetEvent",                              k_SetEvent,                               4, 0, RE5_THUNK_NOLOCK},
    {"SleepEx",                               k_SleepEx,                                8, 0},
    {"TlsAlloc",                              k_TlsAlloc,                               0, 0},
    {"TlsFree",                               k_TlsFree,                                4, 0},
    {"TlsGetValue",                           k_TlsGetValue,                            4, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"TlsSetValue",                           k_TlsSetValue,                            8, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"TryEnterCriticalSection",               k_TryEnterCriticalSection,                4, 0, RE5_THUNK_NOLOCK | RE5_THUNK_FAST},
    {"WaitForMultipleObjects",                k_WaitForMultipleObjects,                16, 0, RE5_THUNK_NOLOCK},
    {"WaitForSingleObject",                   k_WaitForSingleObject,                    8, 0, RE5_THUNK_NOLOCK},
    {0},
};

const re5_import_module re5_mod_kernel32_sync = {"kernel32.dll", k_defs};
