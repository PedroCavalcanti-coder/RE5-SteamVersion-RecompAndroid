/*
 * vk2_profile.h - escolhas do vk2 que dependem da GPU (fornecedor, driver e recursos que ela informa).
 *
 * O vk2 nasceu medido só em Mali (A54, Dimensity 7030). Aqui ficam as escolhas que mudam por fornecedor: a Mali mantém
 * exatamente as de antes (tests/unit/test_vk2_profile.c prova), e a Adreno segue o guia da Qualcomm. Nenhuma escolha
 * olha o nome do modelo. A seleção é uma conta pura (sem Vulkan); quem consulta a GPU é o vk2_dev.c.
 *
 * Chaves (0 = não, 1 = sim; sem a chave vale o perfil):
 *   RE5VK2_PROFILE=mali|adreno|outra  troca o perfil inteiro (comparação A/B no mesmo aparelho)
 *   RE5VK2_REBIND_VB     religar os vertex buffers a cada pipeline (bug da Mali r38)
 *   RE5VK2_MIPGEN        mips e cubos do jogo por compute (alvos ficam MUTABLE + STORAGE)
 *   RE5VK2_MIP_DONTCARE  mips e cubos no passe do jogo, sem carregar o conteúdo antigo (o desenho cobre o nível inteiro)
 *   RE5VK2_BC            texturas DXT em BC nativo, se a GPU tiver; 0 recodifica para ETC2/EAC
 */
#ifndef RE5VK2_PROFILE_H
#define RE5VK2_PROFILE_H

#include <stdint.h>

enum { VK2_GPU_OTHER = 0, VK2_GPU_MALI, VK2_GPU_ADRENO };
enum { VK2_DRV_UNKNOWN = 0, VK2_DRV_QUALCOMM, VK2_DRV_TURNIP };

#define VK2_VENDOR_ARM      0x13B5u
#define VK2_VENDOR_QUALCOMM 0x5143u

typedef struct {
    uint32_t vendor;        /* VkPhysicalDeviceProperties.vendorID */
    uint32_t driver_id;     /* VkDriverId; 0 = o driver não informa */
    const char *name;       /* deviceName: só para reconhecer a Turnip sem driver_id */
    int bc;                 /* BC1, BC2 e BC3 amostráveis (formatos consultados, não só o recurso textureCompressionBC) */
    int etc2;               /* ETC2/EAC RGBA8 amostrável */
    int storage_rgba8;      /* R8G8B8A8_UNORM aceita STORAGE_IMAGE */
} vk2_gpu_caps;

typedef struct {
    const char *profile, *rebind_vb, *mipgen, *mip_dontcare, *bc;   /* valores das variáveis de ambiente (NULL = ausente) */
} vk2_profile_env;

typedef struct {
    int gpu, driver;        /* VK2_GPU_*, VK2_DRV_* */
    int forced;             /* RE5VK2_PROFILE trocou o perfil */
    int rebind_vb, mip_compute, mip_dontcare, bc_native;
    int bc_off;             /* RE5VK2_BC=0: recodificar mesmo com BC (sem ela o formato decide, um a um, como antes) */
} vk2_profile;

void vk2_profile_select(const vk2_gpu_caps *caps, const vk2_profile_env *env, vk2_profile *out);

/* O perfil do processo: padrão de "outra GPU" até o vk2_profile_init. */
const vk2_profile *vk2_profile_get(void);
void vk2_profile_init(const vk2_gpu_caps *caps);   /* lê o ambiente, escolhe e registra no log */

const char *vk2_profile_gpu_name(int gpu);
const char *vk2_profile_driver_name(int driver);

#endif
