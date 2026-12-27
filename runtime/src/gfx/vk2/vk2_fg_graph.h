/*
 * vk2_fg_graph.h - a cadeia de compute da geração de quadros (LSFG 3.1): pirâmide, características, movimento e o quadro
 * do meio. Recebe os shaders da Lossless.dll do jogador (vk2_fg_dll.h, vk2_fg_dxbc.h) e não conhece o vk_device: a bancada
 * tools/framegen roda a mesma cadeia sem o jogo.
 *
 * Ordem das etapas, tamanhos, formatos e constantes: documentados pelo lsfg-vk v1.0.0 (licença MIT, Copyright (c) 2025
 * lsfg-vk). Só a v1: a v2 é GPLv3 e depois CC BY-NC-ND 4.0, e nada dela foi lido nem usado. O texto da licença MIT está em
 * third_party/LICENSES-framegen.md. Diferenças daqui: Vulkan 1.1 sem extensões, uma barreira por etapa (46, e não 100),
 * conjuntos de descritores fixos (6 variantes por quadro) e uma imagem preta de 1x1 no lugar do descritor nulo.
 */
#ifndef RE5VK2_FG_GRAPH_H
#define RE5VK2_FG_GRAPH_H

#include "vk2_core.h"

typedef struct {
    uint32_t w, h;       /* tamanho do quadro */
    float flow;          /* 0,25 a 1: resolução do cálculo de movimento sobre a do quadro */
    int perf;            /* 1 = os shaders do modo de desempenho */
    int relaxed;         /* 1 = min16float vale (RelaxedPrecision) */
    int r8;              /* 1 = o device ligou shaderStorageImageExtendedFormats (R8 gravável) */
    uint32_t max_inv;    /* 0 = o limite da GPU; menor força a divisão dos grupos (teste) */
    VkFormat in_fmt;     /* formato dos quadros de entrada (o do back buffer) */
} vk2_fg_cfg;

typedef struct vk2_fg_graph vk2_fg_graph;

#define VK2_FG_HISTORY 3u   /* quadros reais analisados antes do primeiro gerado bom */

/* NULL = não deu (motivo em err): DLL sem os shaders esperados ou com forma diferente. Os bytes da DLL só são lidos aqui. */
vk2_fg_graph *vk2_fg_graph_new(VkPhysicalDevice phys, VkDevice dev, VkPipelineCache pc, const uint8_t *dll, size_t dll_size,
                               const vk2_fg_cfg *cfg, char *err, size_t errsz);
void vk2_fg_graph_free(vk2_fg_graph *g);   /* device ocioso */

/* Primeiro uso: põe as imagens em GENERAL e zera o histórico (não faz nada depois). Antes da cópia da entrada. */
void vk2_fg_graph_prepare(vk2_fg_graph *g, VkCommandBuffer cb);
/* Imagem de entrada do próximo quadro real: GENERAL, TRANSFER_DST. O chamador copia o quadro para ela antes de analyze e
 * torna a cópia visível ao compute. */
VkImage vk2_fg_graph_input(vk2_fg_graph *g);
/* Grava pirâmide + características do quadro copiado (todo quadro real) e avança o histórico. */
void vk2_fg_graph_analyze(vk2_fg_graph *g, VkCommandBuffer cb);
/* Grava o movimento e o quadro do meio entre os dois últimos analisados. */
void vk2_fg_graph_generate(vk2_fg_graph *g, VkCommandBuffer cb);
/* Resultado (R8G8B8A8_UNORM, w x h), em GENERAL; TRANSFER_SRC e SAMPLED. Gravado no estágio COMPUTE. */
VkImage vk2_fg_graph_output(const vk2_fg_graph *g, VkImageView *view);
uint64_t vk2_fg_graph_bytes(const vk2_fg_graph *g);

#endif
