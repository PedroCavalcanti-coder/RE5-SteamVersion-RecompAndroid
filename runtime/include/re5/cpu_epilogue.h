/*
 * cpu_epilogue.h - anexado ao FIM do cpu.h gerado: a ABI entre o código
 * gerado (generated/src, saída do scripts/run_lift.py) e o runtime.
 *
 * O código gerado só chama estas coisas do runtime:
 *   dispatch(c, va)      call/jmp para outro endereço do guest
 *   RE5_CALL(c, L_xxx)   o mesmo, direto, quando o alvo é constante e gerado
 *   dispatch_jmp(c, va)  jmp indireto (mesmo efeito; separado para diagnóstico)
 *   re5_override(c, va)  corpo escrito à mão (config/overrides.txt)
 *   recomp_cpuid(c)      a CPU que o jogo enxerga (runtime/src/core/cpu_ext.c)
 *   recomp_rdtsc(c)      contador de ciclos virtual
 * e o runtime só chama do código gerado a tabela re5_lifted_table.
 */
#ifndef RE5_CPU_EPILOGUE_H
#define RE5_CPU_EPILOGUE_H

/* Convenção de chamada das funções geradas (Fase 4.1 do PLANO_OTIMIZACAO_X64_NATIVO).
 * -DRE5_LIFTED_SYSV=ON no Windows x64 com GCC/Clang: as funções L_*, os overrides re5_ov_*,
 * os envoltórios re5_wrap_* e o dispatch usam a ABI System V em vez da do Windows. Na do
 * Windows, rsi, rdi e xmm6..xmm15 são do chamado: toda função gerada que os usa os salva e
 * restaura (até 10 movaps por chamada). Na System V todos os xmm e rsi/rdi são do chamador,
 * e o código gerado não precisa deles preservados entre chamadas (o estado do guest mora na
 * CPU). As chamadas do gerado para o runtime (ms_abi) seguem normais. Desligado = vazio. */
#if defined(RE5_LIFTED_SYSV) && defined(_WIN64) && defined(__GNUC__)
#define RE5_LIFTED __attribute__((sysv_abi))
#else
#define RE5_LIFTED
#endif

typedef void (RE5_LIFTED *re5_lifted_fn)(CPU *c);

/* As funções geradas recebem `CPU *RE5_RESTRICT c`: a CPU fica no heap do host
 * e a memória do guest nunca a apelida (run_lift.py). */
#if defined(_MSC_VER)
#define RE5_RESTRICT __restrict
#else
#define RE5_RESTRICT restrict
#endif

/* Na cabeça de cada laço do código gerado (run_lift.py): a memória do guest é
 * relida a cada volta, como no x86. Uma espera ocupada do jogo numa flag que
 * outra thread escreve não pode virar laço infinito por otimização. */
#if defined(_MSC_VER)
#include <intrin.h>
#define RE5_LOOP_BARRIER() _ReadWriteBarrier()
#else
#define RE5_LOOP_BARRIER() __asm__ __volatile__("" ::: "memory")
#endif

/* Laço de espera pura (lift.spin_pause, fase P7): a barreira de sempre mais uma pausa, para a
 * thread que espera não competir com a que escreve a flag (hyper-thread, ARM yield). */
#if defined(__x86_64__) || defined(__i386__)
#define RE5_CPU_PAUSE() __builtin_ia32_pause()
#elif defined(__aarch64__)
#define RE5_CPU_PAUSE() __asm__ __volatile__("yield")
#else
#define RE5_CPU_PAUSE() ((void)0)
#endif
#define RE5_SPIN_BARRIER() do { RE5_LOOP_BARRIER(); RE5_CPU_PAUSE(); } while (0)

typedef struct {
    uint32_t      va;
    re5_lifted_fn fn;
} re5_func_entry;

/* Ordenada por va. Definida por generated/src/re5_dispatch_table.c, ou pelo
 * stub generated/stub/re5_generated_stub.c antes da Fase 2. */
extern const re5_func_entry re5_lifted_table[];
extern const uint32_t       re5_lifted_count;

RE5_LIFTED void dispatch(CPU *c, uint32_t va);
RE5_LIFTED void dispatch_jmp(CPU *c, uint32_t va);
/* call indireto com cache no ponto de chamada (lift.call_site_cache): `site` é um static
 * do próprio call, que guarda o slot da última função gerada chamada dali. Mesmo alvo da
 * vez anterior = sem a busca na tabela. Trilha e preempção iguais às do dispatch. */
RE5_LIFTED void dispatch_ic(CPU *c, uint32_t va, const void **site);
#define RE5_DISPATCH_IC(c, va) do { static const void *re5_ic_; dispatch_ic(c, va, &re5_ic_); } while (0)
RE5_LIFTED void re5_override(CPU *c, uint32_t va);
void recomp_cpuid(CPU *c);
void recomp_rdtsc(CPU *c);
void re5_guest_preempt(void);

/* call/jmp com alvo constante que existe no catálogo: o run_lift.py troca o
 * dispatch(c, va) por uma chamada direta (lift.direct_calls). Fica o ponto de
 * preempção a cada 1024 chamadas, como no dispatch (o modo global do lock
 * depende dele para revezar as threads), contado na CPU da thread. Não entra
 * na trilha de diagnóstico do dispatch. */
#ifdef RE5_CALL_NO_SAFEPOINT
/* -DRE5_CALL_SAFEPOINT=OFF: só o modo hle (thread.c aborta no global), em que o ponto acima só
 * atende o SuspendThread; ele continua no dispatch (as chamadas indiretas). */
#define RE5_CALL_SAFEPOINT_(c) ((void)0)
#else
#define RE5_CALL_SAFEPOINT_(c) do { if ((++(c)->ncalls & 1023u) == 0) re5_guest_preempt(); } while (0)
#endif
#define RE5_CALL(c, fn) do { RE5_CALL_SAFEPOINT_(c); fn(c); } while (0)

/* jmp com alvo constante para outra função (lift.tail_calls): o `return` faz parte do macro.
 * dispatch_tail(c, va) cai no dispatch; RE5_TAILCALL(c, fn) é a chamada direta em posição de
 * cauda - o compilador a faz virar um jmp (-foptimize-sibling-calls, ou RE5_USE_MUSTTAIL com
 * Clang/GCC 15 para garantir), então a pilha do host não cresce a cada jmp entre funções. */
#define dispatch_tail(c, va) do { dispatch(c, va); return; } while (0)
#ifdef RE5_USE_MUSTTAIL
#define RE5_MUSTTAIL __attribute__((musttail))
#else
#define RE5_MUSTTAIL
#endif
#define RE5_TAILCALL(c, fn) do { RE5_CALL_SAFEPOINT_(c); RE5_MUSTTAIL return fn(c); } while (0)

#endif /* RE5_CPU_EPILOGUE_H */
