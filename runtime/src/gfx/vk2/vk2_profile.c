/* vk2_profile.c - escolha por fornecedor de GPU (ver vk2_profile.h). */
#include <stdlib.h>
#include <string.h>

#include "re5/log.h"
#include "vk2_profile.h"

/* VkDriverId, sem depender do vulkan.h (o teste confere os números). */
#define DRIVER_QUALCOMM 8u
#define DRIVER_TURNIP   18u

static vk2_profile g_prof = {.mip_compute = 1, .bc_native = 1};

const char *vk2_profile_gpu_name(int gpu) { return gpu == VK2_GPU_MALI ? "Mali" : gpu == VK2_GPU_ADRENO ? "Adreno" : "outra"; }
const char *vk2_profile_driver_name(int drv)
{
    return drv == VK2_DRV_QUALCOMM ? "Qualcomm (proprietário)" : drv == VK2_DRV_TURNIP ? "Turnip (Mesa)" : "não identificado";
}

/* 0/1 da variável, ou o padrão do perfil. */
static int choose(const char *e, int def) { return e && (*e == '0' || *e == '1') ? *e == '1' : def; }

void vk2_profile_select(const vk2_gpu_caps *c, const vk2_profile_env *env, vk2_profile *o)
{
    memset(o, 0, sizeof *o);
    o->gpu = c->vendor == VK2_VENDOR_ARM ? VK2_GPU_MALI : c->vendor == VK2_VENDOR_QUALCOMM ? VK2_GPU_ADRENO : VK2_GPU_OTHER;
    /* A Turnip também se anuncia com o vendorID da Qualcomm. */
    if (c->driver_id == DRIVER_TURNIP || (!c->driver_id && c->name && strstr(c->name, "Turnip"))) o->driver = VK2_DRV_TURNIP;
    else if (c->driver_id == DRIVER_QUALCOMM || (!c->driver_id && o->gpu == VK2_GPU_ADRENO)) o->driver = VK2_DRV_QUALCOMM;

    if (env->profile && *env->profile) {
        const int was = o->gpu;
        if (!strcmp(env->profile, "mali")) o->gpu = VK2_GPU_MALI;
        else if (!strcmp(env->profile, "adreno")) o->gpu = VK2_GPU_ADRENO;
        else if (!strcmp(env->profile, "outra")) o->gpu = VK2_GPU_OTHER;
        o->forced = o->gpu != was;
    }
    const int adreno = o->gpu == VK2_GPU_ADRENO;

    /* Bug do driver da Mali r38 (perde o binding > 0 na troca de pipeline). Nas outras é trabalho de driver à toa. */
    o->rebind_vb = choose(env->rebind_vb, o->gpu == VK2_GPU_MALI);

    /* Mips e cubos por compute: na Mali-G68 um passe de um quad custa ~350 us e o compute 18 us. O guia da Qualcomm diz o
     * contrário para a Adreno: preferir fragmento a compute, não alternar entre os dois, e evitar MUTABLE_FORMAT antes da
     * 750 (perde UBWC); com poucos draws o driver usa o modo direto, sem tiles. Sem medida em Adreno: conferir com
     * tools/gpu_passes e, se o compute ganhar, trocar aqui. */
    o->mip_compute = choose(env->mipgen, !adreno) && c->storage_rgba8;

    /* No passe, o nível inteiro é coberto: carregar o conteúdo antigo da memória para a GMEM é banda jogada fora. */
    o->mip_dontcare = choose(env->mip_dontcare, adreno);

    /* BC onde houver, em qualquer GPU: recodificar perde qualidade e custa CPU. Desligar só vale se houver ETC2. */
    o->bc_off = !choose(env->bc, 1) && c->etc2;
    o->bc_native = c->bc && !o->bc_off;
}

const vk2_profile *vk2_profile_get(void) { return &g_prof; }

void vk2_profile_init(const vk2_gpu_caps *caps)
{
    const vk2_profile_env env = {getenv("RE5VK2_PROFILE"), getenv("RE5VK2_REBIND_VB"), getenv("RE5VK2_MIPGEN"),
                                 getenv("RE5VK2_MIP_DONTCARE"), getenv("RE5VK2_BC")};
    vk2_profile_select(caps, &env, &g_prof);
    RE5_INFO("vk2", "perfil de GPU: %s%s, '%s', fornecedor 0x%X, driver %s", vk2_profile_gpu_name(g_prof.gpu),
             g_prof.forced ? " (forçado por RE5VK2_PROFILE)" : "", caps->name ? caps->name : "?", caps->vendor,
             vk2_profile_driver_name(g_prof.driver));
    RE5_INFO("vk2", "perfil de GPU, escolhas: RE5VK2_REBIND_VB=%d RE5VK2_MIPGEN=%d RE5VK2_MIP_DONTCARE=%d RE5VK2_BC=%d (a GPU tem: BC %s, ETC2 %s, gravação RGBA8 %s)",
             g_prof.rebind_vb, g_prof.mip_compute, g_prof.mip_dontcare, g_prof.bc_native, caps->bc ? "sim" : "não",
             caps->etc2 ? "sim" : "não", caps->storage_rgba8 ? "sim" : "não");
}
