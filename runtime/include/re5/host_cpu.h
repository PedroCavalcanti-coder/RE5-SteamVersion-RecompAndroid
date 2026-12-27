/*
 * host_cpu.h - nome e clock do processador REAL do aparelho (host_cpu.c).
 *
 * O jogo mostra o nome do processador (tela do benchmark) e o lê de dois lugares: o registro
 * (HKLM\HARDWARE\DESCRIPTION\System\CentralProcessor\0, ProcessorNameString e ~MHz; advapi32.c)
 * e o CPUID (folhas 0x80000002-4; cpu_ext.c). Os dois usam estas funções. Os RECURSOS que o CPUID
 * anuncia (família, modelo, SSE2 sem SSE3...) continuam os que o tradutor implementa: só o nome e
 * o clock são do aparelho.
 */
#ifndef RE5_HOST_CPU_H
#define RE5_HOST_CPU_H

#include <stdint.h>

/* Nome do processador do host, como o Windows o mostraria (até 47 caracteres, o que cabe nas três
 * folhas do CPUID). x86/x64: a marca do CPUID do host. Android: fabricante e modelo do SoC
 * (ro.soc.manufacturer/ro.soc.model ou ro.board.platform) e o clock máximo. RE5_CPU_NAME força. */
const char *re5_host_cpu_name(void);

/* Clock nominal do host em MHz (o ~MHz do registro; o rdtsc do guest conta nessa taxa).
 * Windows: o ~MHz do registro real; Linux/Android: o maior cpuinfo_max_freq; sem nada: 3000. */
uint32_t re5_host_cpu_mhz(void);

#endif /* RE5_HOST_CPU_H */
