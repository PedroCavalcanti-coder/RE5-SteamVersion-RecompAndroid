/*
 * vk2_fg_dll.h - lê os shaders (DXBC) de dentro da Lossless.dll do próprio jogador. Só dados: a DLL nunca é executada,
 * carregada nem copiada para outro lugar. Lógica pura, testada com um PE sintético (tests/unit/test_vk2_framegen.c).
 *
 * A Lossless.dll, os shaders dela e o SPIR-V gerado deles são de terceiros (Lossless Scaling, da THS): nunca entram no
 * git, no APK nem em pacote.
 */
#ifndef RE5VK2_FG_DLL_H
#define RE5VK2_FG_DLL_H

#include <stddef.h>
#include <stdint.h>

typedef struct { const uint8_t *b; size_t n; size_t sec, rsrc; uint32_t nsec; } vk2_fg_dll;

/* b tem de viver enquanto o dll for usado. 0 = ok; -1 = não é um PE com recursos (motivo em err). */
int vk2_fg_dll_open(vk2_fg_dll *d, const uint8_t *b, size_t n, char *err, size_t errsz);

/* Recurso RT_RCDATA (tipo 10) de número id, primeira língua. NULL = não existe ou está fora do arquivo. */
const uint8_t *vk2_fg_dll_rcdata(const vk2_fg_dll *d, uint32_t id, size_t *size);

#endif
