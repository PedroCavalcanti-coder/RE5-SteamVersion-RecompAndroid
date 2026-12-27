/* Testes unitários do módulo de melhorias de IA (re5/ai_mod.h). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "re5/ai_mod.h"
#include "re5/guest_memory.h"
#include "re5/port_config.h"
#include "re5/runtime.h"

const re5_func_entry re5_lifted_table[1] = {{0u, 0}};
const uint32_t re5_lifted_count = 0;

static float read_f32(uint32_t va)
{
    uint32_t u = rd32(va);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static void write_f32(uint32_t va, float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    wr32(va, u);
}

static int near_f(float a, float b) { return fabsf(a - b) < 1e-4f; }

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "test_ai_mod.ini";
    remove(path);
    re5_port_load(path);
    re5_ai_reset();

    /* 1. Estado inicial: tudo Original (0). */
    CHECK(re5_ai_option_count() == RE5_AI_OPT_COUNT);
    for (int i = 0; i < RE5_AI_OPT_COUNT; i++) {
        const re5_ai_option_desc *d = re5_ai_option_info(i);
        CHECK(d != NULL && d->key != NULL && d->label != NULL && d->desc != NULL);
        CHECK(d->nvalues >= 2 && d->nvalues <= 4);
        CHECK_EQ_U32(re5_ai_get(i), 0);
    }
    CHECK(re5_ai_option_info(-1) == NULL && re5_ai_option_info(RE5_AI_OPT_COUNT) == NULL);

    /* 2. Selecionar Perfil "Inteligente" (1) preenche todas as opções da parceira e mantém inimigos originais. */
    CHECK(re5_ai_set(RE5_AI_OPT_PRESET, RE5_AI_PRESET_SMART) == 1);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_PRESET), RE5_AI_PRESET_SMART);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_HEADSHOT), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_MELEE), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_HERB_MIX), 1);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_SMART_HEAL), 1);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_LOOT), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_HAND_AMMO), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_POSITIONING), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_COVER_MODE), 1);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_ATTACK_MODE), 1);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_ENEMY_AGGRO), 0);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_ENEMY_REACT), 0);

    /* 3. Alterar uma opção individual muda automaticamente o perfil para "Personalizado" (3). */
    CHECK(re5_ai_set(RE5_AI_OPT_ENEMY_AGGRO, 2) == 1);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_PRESET), RE5_AI_PRESET_CUSTOM);

    /* 4. Persistência em [ai] no re5_port.ini (sem exportar para variável de ambiente). */
    CHECK(!strcmp(re5_port_get("ai", "enemy_aggro"), "2"));
    CHECK(!strcmp(re5_port_get("ai", "partner_smart_heal"), "1"));
    CHECK(!strcmp(re5_port_get("ai", "partner_positioning"), "2"));
    re5_port_reset();
    CHECK(re5_port_load(path) == 0);
    re5_ai_reset();
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_ENEMY_AGGRO), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_HEADSHOT), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_SMART_HEAL), 1);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_POSITIONING), 2);
    CHECK_EQ_U32(re5_ai_get(RE5_AI_OPT_PRESET), RE5_AI_PRESET_CUSTOM);
    re5_port_apply_env();
    CHECK(getenv("enemy_aggro") == NULL);

    /* 5. Voltar para Perfil "Original" (0) zera todas as opções. */
    CHECK(re5_ai_set(RE5_AI_OPT_PRESET, RE5_AI_PRESET_ORIGINAL) == 1);
    for (int i = 0; i < RE5_AI_OPT_COUNT; i++) CHECK_EQ_U32(re5_ai_get(i), 0);

    /* 6. Aplicação em memória do guest (cPlIntelNpcThink, sEnemy, uEmIntel). */
    CHECK(re5_mem_init() == 0);
    uint32_t npc_va = re5_mem_alloc(0x1000u, RE5_PAGE_READWRITE, "npc");
    uint32_t senemy_va = re5_mem_alloc(0x1000u, RE5_PAGE_READWRITE, "senemy");
    uint32_t emintel_va = re5_mem_alloc(0x1000u, RE5_PAGE_READWRITE, "emintel");
    CHECK(npc_va != 0 && senemy_va != 0 && emintel_va != 0);

    /* Preenche valores originais conhecidos do cPlIntelNpcThink. */
    wr32(npc_va + 0x000u, 0x01049584u);   /* vtable: nunca pode ser sobrescrita */
    write_f32(npc_va + RE5_NPC_OFF_RAND_AIM_BASE, 0.50f);
    write_f32(npc_va + RE5_NPC_OFF_RAND_AIM_ADD,  0.30f);
    write_f32(npc_va + RE5_NPC_OFF_TIMER_FIRE_HND_COVS, 0.80f);
    write_f32(npc_va + RE5_NPC_OFF_TIMER_FIRE_BUR_LOOP, 3.00f);
    write_f32(npc_va + RE5_NPC_OFF_TIMER_DYING_S, 2.00f);
    write_f32(npc_va + RE5_NPC_OFF_TIMER_ITEM_MIX, 2.00f);
    write_f32(npc_va + RE5_NPC_OFF_TIMER_FIND_OM_BREAK, 3.00f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_ACT_NEAR_O_COV, 700.0f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_WPN_RNG_O_COVF, 200.0f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_NO_ITEM_O, 400.0f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_GRAPPLE_NEAR_F, 300.0f);
    write_f32(npc_va + RE5_NPC_OFF_TIMER_GRAPPLE_DISP, 1.00f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_O_COV, 220.0f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_I_COV, 180.0f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_O_ASL, 1600.0f);
    write_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_I_ASL, 180.0f);
    write_f32(npc_va + RE5_NPC_OFF_OFS_READY_FRONT_Z, 100.0f);
    write_f32(npc_va + RE5_NPC_OFF_TIMER_THINK_HAMARI, 5.00f);

    uint32_t snap[RE5_NPC_CONST_BYTES / 4u];
    for (uint32_t i = 0; i < RE5_NPC_CONST_BYTES / 4u; i++) snap[i] = rd32(npc_va + i * 4u);

    /* 6a. Perfil Inteligente no modo Recuado (AttackMode = 0). */
    re5_ai_config cfg;
    CHECK(re5_ai_set(RE5_AI_OPT_PRESET, RE5_AI_PRESET_SMART) == 1);
    re5_ai_get_config(&cfg);
    CHECK(re5_ai_partner_active(&cfg) == 1);
    CHECK(re5_ai_enemy_active(&cfg) == 0);
    re5_ai_apply_npc_think(npc_va, snap, &cfg, 0u);
    CHECK_EQ_U32(rd32(npc_va + 0x000u), 0x01049584u);
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_RAND_AIM_BASE), 0.03f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_TIMER_FIRE_HND_COVS), 0.28f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_TIMER_DYING_S), 0.12f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_TIMER_ITEM_MIX), 0.25f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_TIMER_FIND_OM_BREAK), 0.20f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_DIST_ACT_NEAR_O_COV), 2200.0f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_DIST_WPN_RNG_O_COVF), 1250.0f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_DIST_NO_ITEM_O), 65.0f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_DIST_GRAPPLE_NEAR_F), 80.0f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_TIMER_GRAPPLE_DISP), 0.05f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_OFS_READY_FRONT_Z), -45.0f));
    CHECK(read_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_O_COV) >
          read_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_I_COV) + 70.0f);
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_O_ASL), 1600.0f)); /* só muda no modo Ataque */

    /* 6b. Mesmo perfil no modo Ataque (AttackMode = 1): corta spray de 3.0s -> 0.45s e mantém histerese O > I. */
    re5_ai_apply_npc_think(npc_va, snap, &cfg, 1u);
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_TIMER_FIRE_BUR_LOOP), 0.45f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_O_ASL), 720.0f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_DIST_PT_RANGE_I_ASL), 260.0f));
    CHECK(near_f(read_f32(npc_va + RE5_NPC_OFF_TIMER_FIRE_HND_COVS), 0.80f));   /* Cover voltou ao snapshot */

    /* 6c. Voltar para Original restaura exatamente todos os valores do snapshot. */
    CHECK(re5_ai_set(RE5_AI_OPT_PRESET, RE5_AI_PRESET_ORIGINAL) == 1);
    re5_ai_get_config(&cfg);
    re5_ai_apply_npc_think(npc_va, snap, &cfg, 1u);
    for (uint32_t i = 0; i < RE5_NPC_CONST_BYTES / 4u; i++)
        CHECK_EQ_U32(rd32(npc_va + i * 4u), snap[i]);

    /* 6d. Inimigos: sEnemy AttackRights e uEmIntel reação. */
    wr32(senemy_va + RE5_SENEMY_OFF_ATK_MAX_0, 3u);
    wr32(senemy_va + RE5_SENEMY_OFF_ATK_MAX_1, 3u);
    wr32(senemy_va + RE5_SENEMY_OFF_ATK_MAX_2, 3u);
    wr8(senemy_va + RE5_SENEMY_OFF_ARMY_WAIT_FLAG, 1u);
    write_f32(senemy_va + RE5_SENEMY_OFF_ARMY_WAIT_TIMER, 2.5f);

    wr8(emintel_va + RE5_EMINTEL_OFF_WAIT_FLAG, 1u);
    wr32(emintel_va + RE5_EMINTEL_OFF_WAIT_FRAMES, 9u);

    CHECK(re5_ai_set(RE5_AI_OPT_ENEMY_AGGRO, 2) == 1);   /* Horda */
    CHECK(re5_ai_set(RE5_AI_OPT_ENEMY_REACT, 1) == 1);   /* Rapida */
    re5_ai_get_config(&cfg);
    CHECK(re5_ai_enemy_active(&cfg) == 1);
    re5_ai_apply_senemy(senemy_va, &cfg);
    CHECK_EQ_U32(rd32(senemy_va + RE5_SENEMY_OFF_ATK_MAX_0), 8u);
    CHECK_EQ_U32(rd32(senemy_va + RE5_SENEMY_OFF_ATK_MAX_1), 8u);
    CHECK_EQ_U32(rd32(senemy_va + RE5_SENEMY_OFF_ATK_MAX_2), 8u);
    CHECK_EQ_U32(rd8(senemy_va + RE5_SENEMY_OFF_ARMY_WAIT_FLAG), 0u);
    CHECK(near_f(read_f32(senemy_va + RE5_SENEMY_OFF_ARMY_WAIT_TIMER), 0.0f));

    re5_ai_apply_emintel(emintel_va, &cfg);
    CHECK_EQ_U32(rd8(emintel_va + RE5_EMINTEL_OFF_WAIT_FLAG), 1u);
    CHECK_EQ_U32(rd32(emintel_va + RE5_EMINTEL_OFF_WAIT_FRAMES), 2u);

    CHECK(re5_ai_set(RE5_AI_OPT_ENEMY_REACT, 2) == 1);   /* Instantanea */
    re5_ai_get_config(&cfg);
    re5_ai_apply_emintel(emintel_va, &cfg);
    CHECK_EQ_U32(rd8(emintel_va + RE5_EMINTEL_OFF_WAIT_FLAG), 0u);
    CHECK_EQ_U32(rd32(emintel_va + RE5_EMINTEL_OFF_WAIT_FRAMES), 0u);

    re5_mem_shutdown();
    remove(path);
    CHECK_DONE();
}
