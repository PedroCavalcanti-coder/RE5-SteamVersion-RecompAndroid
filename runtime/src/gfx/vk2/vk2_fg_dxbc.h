/*
 * vk2_fg_dxbc.h - compute shader DXBC (SM5) -> SPIR-V 1.3 (Vulkan 1.1), só com as instruções que os shaders de geração de
 * quadros usam. Instrução, operando ou recurso fora dessa lista = erro com o nome/número e a posição (D8: nada de adivinhar).
 *
 * Sem feature opcional no caminho comum: as imagens de escrita levam o formato no próprio shader, e o min16float do HLSL vira
 * RelaxedPrecision (a Mali usa 16 bits por conta própria; não precisa de shaderFloat16).
 *
 * Bindings no descriptor set 0: cb = 0; sN = 16+N; tN = 32+N; uN = 48+N.
 */
#ifndef RE5VK2_FG_DXBC_H
#define RE5VK2_FG_DXBC_H

#include <stddef.h>
#include <stdint.h>

#define VK2_FG_B_CB 0u
#define VK2_FG_B_SAMP 16u
#define VK2_FG_B_SRV 32u
#define VK2_FG_B_UAV 48u

/* SpvImageFormat das saídas */
#define VK2_FG_SPV_RGBA16F 2u
#define VK2_FG_SPV_RGBA8 4u
#define VK2_FG_SPV_R8 15u

typedef struct { uint8_t cb, samp, srv, uav; uint16_t tg[3]; uint16_t cb_regs; uint32_t instr; } vk2_fg_refl;

/* Conta recursos e confere a forma do arquivo, sem traduzir. 0 = ok. */
int vk2_fg_dxbc_reflect(const uint8_t *code, size_t n, vk2_fg_refl *r, char *err, size_t errsz);

/* uav_fmt: um SpvImageFormat para todas as saídas. relaxed: 0 ignora o min16float (tudo em 32 bits).
 * max_inv: maxComputeWorkGroupInvocations do device. O grupo do shader pode passar disso (32x32 = 1024; a Mali-G68 aceita 512, o Vulkan
 * só garante 128): aí cada invocação faz o papel de 2, 4 ou 8 threads do D3D, uma depois da outra em cada trecho entre barreiras. O
 * dispatch não muda (r->tg continua o do shader). *out é do chamador (free). 0 = ok. */
int vk2_fg_dxbc_to_spirv(const uint8_t *code, size_t n, uint32_t uav_fmt, int relaxed, uint32_t max_inv, uint32_t **out, size_t *nwords,
                         vk2_fg_refl *r, char *err, size_t errsz);

#endif
