/* test_vk2_profile.c - escolhas do vk2 por fornecedor de GPU (vk2_profile.h). A primeira parte prova que a Mali continua
 * como antes do perfil: a conta antiga de cada escolha está escrita aqui, copiada do código do 0.2.3-t9. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>

#include "check.h"
#include "re5/log.h"
#include "../../runtime/src/gfx/vk2/vk2_profile.h"

/* O log do jogo, guardado: o perfil tem de sair nele na abertura. */
static char g_log[2048];
void re5_log(re5_log_level level, const char *channel, const char *fmt, ...)
{
    (void)level; (void)channel;
    size_t n = strlen(g_log);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
    va_end(ap);
}

static vk2_profile sel(vk2_gpu_caps c, vk2_profile_env e)
{
    vk2_profile p;
    vk2_profile_select(&c, &e, &p);
    return p;
}

/* 0.2.3-t9: vk2_draw.c (religar vértices) e vk2_mipgen.c (compute). */
static int old_rebind(const char *e, uint32_t vendor) { return e && (*e == '0' || *e == '1') ? *e == '1' : vendor == 0x13B5u; }
static int old_mipgen(const char *e, int sup) { return !(e && *e == '0') && sup; }

int main(void)
{
    static const char *const v[] = {NULL, "", "0", "1", "x"};
    static const uint32_t old_gpus[] = {VK2_VENDOR_ARM, 0x1002, 0x8086, 0x10DE, 0x1010, 0x144D};   /* tudo menos Qualcomm */
    CHECK(VK_DRIVER_ID_QUALCOMM_PROPRIETARY == 8 && VK_DRIVER_ID_MESA_TURNIP == 18);

    /* Mali (e as outras): igual ao t9 em toda combinação de recurso e de chave que já existia */
    for (size_t g = 0; g < sizeof old_gpus / sizeof *old_gpus; g++)
        for (int m = 0; m < 8; m++)
            for (int a = 0; a < 5; a++)
                for (int b = 0; b < 5; b++) {
                    const vk2_gpu_caps c = {old_gpus[g], 0, "Mali-G68", m & 1, m >> 1 & 1, m >> 2 & 1};
                    const vk2_profile p = sel(c, (vk2_profile_env){.rebind_vb = v[a], .mipgen = v[b]});
                    CHECK(p.rebind_vb == old_rebind(v[a], c.vendor));
                    CHECK(p.mip_compute == old_mipgen(v[b], c.storage_rgba8));
                    CHECK(p.mip_dontcare == 0);            /* não existia */
                    CHECK(p.bc_native == c.bc);            /* BC se a GPU tiver, senão ETC2 */
                    CHECK(p.bc_off == 0);                  /* o formato continua decidindo um a um */
                    CHECK(!p.forced);
                }
    CHECK(sel((vk2_gpu_caps){VK2_VENDOR_ARM, 9, "Mali-G68", 0, 1, 1}, (vk2_profile_env){0}).gpu == VK2_GPU_MALI);

    /* Adreno, driver da Qualcomm sem BC (865) e com BC */
    const vk2_gpu_caps q = {VK2_VENDOR_QUALCOMM, VK_DRIVER_ID_QUALCOMM_PROPRIETARY, "Adreno (TM) 650", 0, 1, 1};
    vk2_profile p = sel(q, (vk2_profile_env){0});
    CHECK(p.gpu == VK2_GPU_ADRENO && p.driver == VK2_DRV_QUALCOMM && !p.forced);
    CHECK(!p.rebind_vb && !p.mip_compute && p.mip_dontcare && !p.bc_native);
    vk2_gpu_caps t = {VK2_VENDOR_QUALCOMM, VK_DRIVER_ID_MESA_TURNIP, "Turnip Adreno (TM) 650", 1, 1, 1};
    p = sel(t, (vk2_profile_env){0});
    CHECK(p.gpu == VK2_GPU_ADRENO && p.driver == VK2_DRV_TURNIP && p.bc_native && !p.mip_compute);
    t.driver_id = 0;   /* driver sem VkPhysicalDeviceDriverProperties: pelo nome */
    CHECK(sel(t, (vk2_profile_env){0}).driver == VK2_DRV_TURNIP);
    t.name = "Adreno (TM) 640";
    CHECK(sel(t, (vk2_profile_env){0}).driver == VK2_DRV_QUALCOMM);
    t.name = NULL;
    CHECK(sel(t, (vk2_profile_env){0}).driver == VK2_DRV_QUALCOMM);

    /* cada chave força e desliga */
    p = sel(q, (vk2_profile_env){.rebind_vb = "1", .mipgen = "1", .mip_dontcare = "0"});
    CHECK(p.rebind_vb && p.mip_compute && !p.mip_dontcare);
    vk2_gpu_caps ns = q;
    ns.storage_rgba8 = 0;
    CHECK(!sel(ns, (vk2_profile_env){.mipgen = "1"}).mip_compute);   /* forçar não inventa suporte */
    CHECK(!sel(q, (vk2_profile_env){.bc = "1"}).bc_native);
    t.bc = t.etc2 = 1;
    CHECK(!sel(t, (vk2_profile_env){.bc = "0"}).bc_native && sel(t, (vk2_profile_env){.bc = "0"}).bc_off);
    t.etc2 = 0;
    CHECK(sel(t, (vk2_profile_env){.bc = "0"}).bc_native);           /* sem ETC2 não há para onde ir */

    /* o perfil inteiro, para comparar no mesmo aparelho */
    p = sel(q, (vk2_profile_env){.profile = "mali"});
    CHECK(p.gpu == VK2_GPU_MALI && p.forced && p.rebind_vb && p.mip_compute && !p.mip_dontcare);
    CHECK(sel((vk2_gpu_caps){VK2_VENDOR_ARM, 9, "Mali", 0, 1, 1}, (vk2_profile_env){.profile = "adreno"}).mip_dontcare);
    CHECK(!sel(q, (vk2_profile_env){.profile = "auto"}).forced);

    /* o que o jogo usa: lê o ambiente */
#if defined(_WIN32)
    _putenv("RE5VK2_MIPGEN=1");
#else
    setenv("RE5VK2_MIPGEN", "1", 1);
#endif
    vk2_profile_init(&q);
    CHECK(vk2_profile_get()->gpu == VK2_GPU_ADRENO && vk2_profile_get()->mip_compute);
    CHECK(strstr(g_log, "perfil de GPU: Adreno, 'Adreno (TM) 650', fornecedor 0x5143, driver Qualcomm"));
    CHECK(strstr(g_log, "RE5VK2_REBIND_VB=0 RE5VK2_MIPGEN=1 RE5VK2_MIP_DONTCARE=1 RE5VK2_BC=0"));
    CHECK_DONE();
}
