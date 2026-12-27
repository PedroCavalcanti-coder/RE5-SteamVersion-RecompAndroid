/*
 * ai_mod.c - melhorias configuráveis de IA da parceira e dos inimigos (ver re5/ai_mod.h).
 *
 * Envoltórios registrados em config/wraps.txt:
 *   0x00CAC800  cPlIntelNpcThink::init              captura snapshot exato das constantes originais
 *   0x00CBEF60  cPlIntelNpcThink::update            aplica perfil/modo (Recuado vs Ataque) ao vivo
 *   0x00CBE580  cPlIntelNpcThink::think             mantém coleta de caixas/itens com o jogador andando
 *   0x00CA5FE0  cPlIntelNpcThink::getAimPoint       mira na cabeça (mLookJointNo 0x00CE0800) e corrige bug do AttackMode
 *   0x00CA60B0  cPlIntelNpcThink::checkGrapple      libera golpes físicos e combos conjuntos (al=0 libera, al=1 bloqueia)
 *   0x00CA7980  cPlIntelNpcThink::tryItemMix        combina Erva Vermelha + Verde sem pular trava de animação
 *   0x00CB0F30  cPlIntelNpcThink::needsHeal         impede desperdício de First Aid Spray / V+V com dano leve
 *   0x00CA77D0  cPlIntelNpcThink::findAmmoToHand    entrega munição (+Magnum 0x205) fora de combate com watchdog
 *   0x007B0C50  sEnemy::update                      aumenta cotas de ataque simultâneo (AttackRights) e reduz espera
 *   0x00963290  uEmIntel::update                    reduz/zera atraso artificial de reação da IA inimiga
 */
#include "re5/ai_mod.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "re5/log.h"
#include "re5/port_config.h"
#include "re5/runtime.h"

/* ---- metadados das opções (ASCII puro para renderização nativa em 0x00A17500) ---- */

static const re5_ai_option_desc g_ai_opts[RE5_AI_OPT_COUNT] = {
    [RE5_AI_OPT_PRESET] = {
        "preset", "IA: Perfil Geral",
        "Seleciona perfil pronto ou personaliza cada funcao abaixo.",
        4, {"Original", "Inteligente", "Tatico", "Personalizado"},
    },
    [RE5_AI_OPT_HEADSHOT] = {
        "partner_headshot", "IA Parceira: Mira Cabeca",
        "Faz a parceira mirar na cabeca/ponto fraco com alta precisao.",
        3, {"Original", "Frequente", "Prioridade"},
    },
    [RE5_AI_OPT_MELEE] = {
        "partner_melee", "IA Parceira: Golpes/Combo",
        "Salva agarroes rapido e emenda golpe conjunto em atordoados.",
        3, {"Original", "Ativo", "Combo Conjunto"},
    },
    [RE5_AI_OPT_HERB_MIX] = {
        "partner_herb_mix", "IA Parceira: Misturar Ervas",
        "Combina erva verde e vermelha automaticamente quando livre.",
        2, {"Original", "Auto (V+V)"},
    },
    [RE5_AI_OPT_SMART_HEAL] = {
        "partner_smart_heal", "IA Parceira: Uso de Cura",
        "Evita gastar Spray e Erva V+V com dano leve; socorre Dying na hora.",
        3, {"Original", "Sem Desperdicio", "So Critico"},
    },
    [RE5_AI_OPT_LOOT] = {
        "partner_loot", "IA Parceira: Caixas/Itens",
        "Quebra caixas e coleta itens pelo cenario mesmo com voce andando.",
        3, {"Original", "Por Perto", "Vasculhar Tudo"},
    },
    [RE5_AI_OPT_HAND_AMMO] = {
        "partner_hand_ammo", "IA Parceira: Dar Municao",
        "Entrega municao das armas do jogador quando perto e fora de perigo.",
        3, {"Original", "Armas Jogador", "Proativo+Magnum"},
    },
    [RE5_AI_OPT_POSITIONING] = {
        "partner_positioning", "IA Parceira: Posicao/Esquiva",
        "Sai da sua linha de tiro, nao trava portas e desvia mais rapido.",
        3, {"Original", "Flanco Limpo", "Flanco+Esquiva"},
    },
    [RE5_AI_OPT_COVER_MODE] = {
        "partner_cover_mode", "IA Modo Recuado (Cover)",
        "Comportamento no modo Recuado: suporte preciso de medio alcance.",
        3, {"Original", "Suporte Preciso", "Economico"},
    },
    [RE5_AI_OPT_ATTACK_MODE] = {
        "partner_attack_mode", "IA Modo Ataque (Attack)",
        "Comportamento no modo Ataque: rajadas curtas sem fugir 16m longe.",
        3, {"Original", "Rajada Curta", "Assalto Total"},
    },
    [RE5_AI_OPT_ENEMY_AGGRO] = {
        "enemy_aggro", "IA Inimigos: Agressividade",
        "Aumenta quantos inimigos podem atacar ao mesmo tempo.",
        3, {"Original", "Agressivo", "Horda"},
    },
    [RE5_AI_OPT_ENEMY_REACT] = {
        "enemy_react", "IA Inimigos: Reacao",
        "Reduz o atraso de resposta dos inimigos em combate.",
        3, {"Original", "Rapida", "Instantanea"},
    },
};

/* Valores de cada perfil pronto (índices RE5_AI_OPT_*). */
static const int g_presets[3][RE5_AI_OPT_COUNT] = {
    /* 0: Original — tudo desligado */
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    /* 1: Inteligente — parceira completa e inteligente, inimigos originais */
    {1, 2, 2, 1, 1, 2, 2, 2, 1, 1, 0, 0},
    /* 2: Tatico — parceira tática + cura econômica + inimigos mais agressivos e rápidos */
    {2, 2, 2, 1, 2, 2, 2, 2, 1, 2, 1, 1},
};

static re5_ai_config g_cfg;
static int g_loaded;
static int g_env_enabled = -1;

/* Snapshot das constantes originais de cPlIntelNpcThink (+0x0000..+0x046C). */
#define NPC_CONST_WORDS (RE5_NPC_CONST_BYTES / 4u)
static uint32_t g_npc_snap_va;
static uint32_t g_npc_snap[NPC_CONST_WORDS];
static int g_npc_snap_valid;
static uint32_t g_aim_counter;

/* Watchdog do estado 10 (PT_HAND_BL) para a parceira nunca travar segurando caixa de munição. */
static uint32_t g_hand_ammo_frames;
static uint32_t g_hand_ammo_cooldown;

static int ai_env_enabled(void)
{
    if (g_env_enabled < 0) {
        const char *e = getenv("RE5_AI_MOD");
        g_env_enabled = !(e && !strcmp(e, "0"));
        if (!g_env_enabled)
            RE5_INFO("ai_mod", "melhorias de IA desligadas por RE5_AI_MOD=0");
    }
    return g_env_enabled;
}

static int clamp_opt(int opt, int val)
{
    if (opt < 0 || opt >= RE5_AI_OPT_COUNT) return 0;
    if (val < 0) return 0;
    if (val >= g_ai_opts[opt].nvalues) return g_ai_opts[opt].nvalues - 1;
    return val;
}

static int matches_preset(const re5_ai_config *c, int preset)
{
    for (int i = 1; i < RE5_AI_OPT_COUNT; i++)
        if (c->values[i] != g_presets[preset][i]) return 0;
    return 1;
}

static void sync_preset_label(re5_ai_config *c)
{
    for (int p = 0; p < 3; p++) {
        if (matches_preset(c, p)) {
            c->values[RE5_AI_OPT_PRESET] = p;
            return;
        }
    }
    c->values[RE5_AI_OPT_PRESET] = RE5_AI_PRESET_CUSTOM;
}

static void save_all(void)
{
    char buf[16];
    for (int i = 0; i < RE5_AI_OPT_COUNT; i++) {
        snprintf(buf, sizeof buf, "%d", g_cfg.values[i]);
        re5_port_set("ai", g_ai_opts[i].key, buf);
    }
    if (re5_port_save(NULL) != 0)
        RE5_WARN("ai_mod", "não gravou [ai] no re5_port.ini");
}

static void load_config(void)
{
    if (g_loaded) return;
    g_loaded = 1;
    int preset = clamp_opt(RE5_AI_OPT_PRESET,
                           re5_port_get_int("ai", g_ai_opts[RE5_AI_OPT_PRESET].key, 0));
    int any_individual = 0;
    for (int i = 1; i < RE5_AI_OPT_COUNT; i++) {
        const char *raw = re5_port_get("ai", g_ai_opts[i].key);
        if (raw != NULL) {
            any_individual = 1;
            g_cfg.values[i] = clamp_opt(i, atoi(raw));
        } else if (preset >= 1 && preset <= 2) {
            /* Chave nova ainda ausente num re5_port.ini antigo herda o padrão do perfil ativo. */
            g_cfg.values[i] = g_presets[preset][i];
        } else {
            g_cfg.values[i] = 0;
        }
    }
    if (!any_individual && preset >= 0 && preset < 3) {
        for (int i = 0; i < RE5_AI_OPT_COUNT; i++) g_cfg.values[i] = g_presets[preset][i];
    } else {
        sync_preset_label(&g_cfg);
    }
}

int re5_ai_option_count(void) { return RE5_AI_OPT_COUNT; }

const re5_ai_option_desc *re5_ai_option_info(int opt)
{
    return (opt >= 0 && opt < RE5_AI_OPT_COUNT) ? &g_ai_opts[opt] : NULL;
}

void re5_ai_reset(void)
{
    g_loaded = 0;
    g_env_enabled = -1;
    g_npc_snap_valid = 0;
    g_npc_snap_va = 0;
    g_aim_counter = 0;
    g_hand_ammo_frames = 0;
    g_hand_ammo_cooldown = 0;
    memset(&g_cfg, 0, sizeof g_cfg);
}

int re5_ai_get(int opt)
{
    if (opt < 0 || opt >= RE5_AI_OPT_COUNT) return 0;
    load_config();
    return g_cfg.values[opt];
}

int re5_ai_set(int opt, int value)
{
    if (opt < 0 || opt >= RE5_AI_OPT_COUNT) return 0;
    load_config();
    value = clamp_opt(opt, value);
    if (value == g_cfg.values[opt]) return 0;

    if (opt == RE5_AI_OPT_PRESET) {
        g_cfg.values[RE5_AI_OPT_PRESET] = value;
        if (value >= 0 && value < 3) {
            for (int i = 1; i < RE5_AI_OPT_COUNT; i++)
                g_cfg.values[i] = g_presets[value][i];
        }
    } else {
        g_cfg.values[opt] = value;
        sync_preset_label(&g_cfg);
    }
    save_all();
    RE5_INFO("ai_mod", "%s = %s (perfil=%s)", g_ai_opts[opt].label, g_ai_opts[opt].values[value],
             g_ai_opts[RE5_AI_OPT_PRESET].values[g_cfg.values[RE5_AI_OPT_PRESET]]);
    return 1;
}

int re5_ai_adjust(int opt, int dir)
{
    if (opt < 0 || opt >= RE5_AI_OPT_COUNT) return 0;
    return re5_ai_set(opt, re5_ai_get(opt) + dir);
}

uint32_t re5_ai_arrows(int opt)
{
    if (opt < 0 || opt >= RE5_AI_OPT_COUNT) return 0;
    int v = re5_ai_get(opt);
    return (v > 0 ? 1u : 0u) | (v < g_ai_opts[opt].nvalues - 1 ? 2u : 0u);
}

void re5_ai_get_config(re5_ai_config *out)
{
    if (!out) return;
    if (!ai_env_enabled()) {
        memset(out, 0, sizeof *out);
        return;
    }
    load_config();
    *out = g_cfg;
}

int re5_ai_partner_active(const re5_ai_config *cfg)
{
    if (!cfg) return 0;
    return cfg->values[RE5_AI_OPT_HEADSHOT] || cfg->values[RE5_AI_OPT_MELEE] ||
           cfg->values[RE5_AI_OPT_HERB_MIX] || cfg->values[RE5_AI_OPT_SMART_HEAL] ||
           cfg->values[RE5_AI_OPT_LOOT] || cfg->values[RE5_AI_OPT_HAND_AMMO] ||
           cfg->values[RE5_AI_OPT_POSITIONING] || cfg->values[RE5_AI_OPT_COVER_MODE] ||
           cfg->values[RE5_AI_OPT_ATTACK_MODE];
}

int re5_ai_enemy_active(const re5_ai_config *cfg)
{
    if (!cfg) return 0;
    return cfg->values[RE5_AI_OPT_ENEMY_AGGRO] || cfg->values[RE5_AI_OPT_ENEMY_REACT];
}

/* ---- helpers de leitura/escrita de float no guest ---- */

static inline void wrf32_g(uint32_t va, float v)
{
    uint32_t u;
    memcpy(&u, &v, sizeof u);
    wr32(va, u);
}

static inline float rdf32_g(uint32_t va)
{
    uint32_t u = rd32(va);
    float v;
    memcpy(&v, &u, sizeof v);
    return v;
}

/* ---- aplicadores puros de constantes em memória do guest ---- */

void re5_ai_apply_npc_think(uint32_t self, const uint32_t *orig_consts,
                            const re5_ai_config *cfg, uint32_t attack_mode)
{
    if (!self || !orig_consts || !cfg) return;

    /* 1. Sempre restaura a base original (a partir de +0x0004 para nunca tocar a vtable em +0x0000). */
    for (uint32_t i = 1; i < NPC_CONST_WORDS; i++)
        wr32(self + i * 4u, orig_consts[i]);

    if (!re5_ai_partner_active(cfg)) return;

    /* Navegação mais fluida e recuperação anti-travamento (Hamari 5.0s -> 1.5s, Path 1.0s -> 0.35s). */
    wrf32_g(self + RE5_NPC_OFF_TIMER_THINK_HAMARI,  1.50f);
    wrf32_g(self + RE5_NPC_OFF_TIMER_TRACE_PATH,    0.35f);
    wrf32_g(self + RE5_NPC_OFF_TIMER_TRACE_HITCK,   0.30f);
    wrf32_g(self + RE5_NPC_OFF_TIMER_NO_FIND_GOAL,  0.20f);

    /* 2. Precisão e mira na cabeça */
    int headshot = cfg->values[RE5_AI_OPT_HEADSHOT];
    if (headshot == 1) {
        wrf32_g(self + RE5_NPC_OFF_RAND_AIM_BASE,     0.14f);
        wrf32_g(self + RE5_NPC_OFF_RAND_AIM_ADD,      0.08f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_AIM_JOINT,   0.30f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIGHT_RIFLE, 0.04f);
    } else if (headshot >= 2) {
        wrf32_g(self + RE5_NPC_OFF_RAND_AIM_BASE,     0.03f);
        wrf32_g(self + RE5_NPC_OFF_RAND_AIM_ADD,      0.02f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_AIM_JOINT,   0.12f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIGHT_COV_S, 0.02f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIGHT_COV_F, 0.02f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIGHT_ASL,   0.03f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIGHT_RIFLE, 0.02f);
    }

    /* 3. Agarrões, socorro em Dying e golpes físicos / combo conjunto.
     * Nota de engenharia reversa (0x00CA60B0 / 0x00CA6324):
     *   - DIST_GRAPPLE_NEAR_N/F são raios em torno do JOGADOR onde a parceira CEDE o golpe (menor = ataca mais).
     *   - TIMER_GRAPPLE_DISP (+0x140) é o tempo que ela ESPERA antes de bater num atordoado (menor = emenda na hora). */
    int melee = cfg->values[RE5_AI_OPT_MELEE];
    if (melee == 1) {
        wrf32_g(self + RE5_NPC_OFF_TIMER_DYING_S,       0.35f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_DYING_F,       0.18f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_HELP_S,        0.20f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_HELP_F,        0.08f);
        wrf32_g(self + RE5_NPC_OFF_HATE_HELP_PARTNER,   260.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_GRAPPLE_NEAR_N, 80.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_GRAPPLE_NEAR_F, 140.0f);
        wrf32_g(self + RE5_NPC_OFF_NUM_NO_GRAPPLE,      6.0f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_FIND_GRAPPLE,  0.04f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_GRAPPLE_DISP,  0.20f);
    } else if (melee >= 2) {
        wrf32_g(self + RE5_NPC_OFF_TIMER_DYING_S,       0.12f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_DYING_F,       0.06f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_HELP_S,        0.08f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_HELP_F,        0.04f);
        wrf32_g(self + RE5_NPC_OFF_HATE_HELP_PARTNER,   420.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_GRAPPLE_NEAR_N, 40.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_GRAPPLE_NEAR_F, 80.0f);
        wrf32_g(self + RE5_NPC_OFF_NUM_NO_GRAPPLE,      8.0f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_FIND_GRAPPLE,  0.02f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_GRAPPLE_DISP,  0.05f);
        /* Garante alcance de busca (+0x6B8) amplo para enxergar atordoados mesmo no modo Cover. */
        if (rdf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_O_COV) < 1100.0f) {
            wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_O_COV, 1100.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_I_COV, 950.0f);
        }
    }

    /* 4. Socorro imediato em Dying também quando Uso de Cura Inteligente está ligado */
    if (cfg->values[RE5_AI_OPT_SMART_HEAL] >= 1 && melee == 0) {
        wrf32_g(self + RE5_NPC_OFF_TIMER_DYING_S, 0.20f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_DYING_F, 0.10f);
    }

    /* 5. Combinação automática de ervas (2.0s -> 0.25s, respeitando trava de inventário livre) */
    if (cfg->values[RE5_AI_OPT_HERB_MIX] >= 1) {
        wrf32_g(self + RE5_NPC_OFF_TIMER_ITEM_MIX, 0.25f);
    }

    /* 6. Quebrar caixas (OM BREAK) e coletar itens (ITEM GET):
     *    - Expande DIST_AREA_ACTION_NEAR_O/I_COV (+0x220/+0x224 -> alimenta [self + 0x6B8], o raio real de busca!).
     *    - Reduz timers pós-porta/evento (+0x0FC/+0x100/+0x104 -> alimenta [self + 0x7E0]).
     *    - Reduz zona de reserva na frente do jogador (+0x2EC/+0x2F0/+0x31C). */
    int loot = cfg->values[RE5_AI_OPT_LOOT];
    if (loot == 1) {
        wrf32_g(self + RE5_NPC_OFF_TIMER_FIND_OM_BREAK, 0.50f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_FIND_ITEM_GET, 0.50f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_ROOM,  0.40f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_EVENT, 0.50f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_HIDE,  0.40f);
        wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_O_COV, 1300.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_I_COV, 1150.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_NO_ITEM_O,      150.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_NO_ITEM_I,      110.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_NO_ITEM_NEAR,   60.0f);
        wrf32_g(self + RE5_NPC_OFF_ANG_NO_ITEM_GET,     40.0f);
    } else if (loot >= 2) {
        wrf32_g(self + RE5_NPC_OFF_TIMER_FIND_OM_BREAK, 0.20f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_FIND_ITEM_GET, 0.20f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_ROOM,  0.15f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_EVENT, 0.20f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_HIDE,  0.15f);
        wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_O_COV, 2200.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_I_COV, 2000.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_O_ASL, 2500.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_ACT_NEAR_I_ASL, 2300.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_NO_ITEM_O,      65.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_NO_ITEM_I,      40.0f);
        wrf32_g(self + RE5_NPC_OFF_DIST_NO_ITEM_NEAR,   25.0f);
        wrf32_g(self + RE5_NPC_OFF_ANG_NO_ITEM_GET,     0.0f);
    }

    /* 7. Posicionamento fora da mira do jogador e esquiva rápida de ataques/dinamites */
    int pos = cfg->values[RE5_AI_OPT_POSITIONING];
    if (pos >= 1) {
        /* Em vanilla, READY_FRONT (Z=+100) e FOLLOW_WALK_COV (Z=+100) colocam a parceira 1m NA FRENTE do jogador!
         * Recuamos para o flanco esquerdo-traseiro (Z negativo) e aceleramos o passo lateral (PT_SIDE). */
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIDE_FAR,      pos >= 2 ? 0.12f : 0.18f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIDE_DIR_NORM, pos >= 2 ? 0.12f : 0.18f);
        wrf32_g(self + RE5_NPC_OFF_TIMER_SIDE_DIR_BTL,  pos >= 2 ? 0.20f : 0.28f);
        wrf32_g(self + RE5_NPC_OFF_DIST_PARTNER_SIDE,   pos >= 2 ? 120.0f : 110.0f);
        wrf32_g(self + RE5_NPC_OFF_OFS_READY_FRONT_X,  -95.0f);
        wrf32_g(self + RE5_NPC_OFF_OFS_READY_FRONT_Z,  -45.0f);
        wrf32_g(self + RE5_NPC_OFF_OFS_READY_SIDE_X,  -115.0f);
        wrf32_g(self + RE5_NPC_OFF_OFS_READY_SIDE_Z,   -35.0f);
        wrf32_g(self + RE5_NPC_OFF_OFS_FOLLOW_COV_X,   -95.0f);
        wrf32_g(self + RE5_NPC_OFF_OFS_FOLLOW_COV_Z,   -55.0f);
        if (pos >= 2) {
            wrf32_g(self + RE5_NPC_OFF_TIMER_AWAY,         0.15f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_HIDE_ATK_END, 0.18f);
            wrf32_g(self + RE5_NPC_OFF_DIST_TGT_AWAY_O,    750.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_TGT_AWAY_I,    420.0f);
        }
    }

    /* 8. Ajustes específicos por modo atual (AttackMode: 0 = Recuado/Cover, 1 = Ataque/Attack).
     *    Sempre mantém histerese saudável (O > I + 75cm) para a movimentação nunca oscilar ou travar. */
    if (attack_mode == 0u) {
        int cov = cfg->values[RE5_AI_OPT_COVER_MODE];
        if (cov == 1) {
            /* Suporte Preciso: corrige o alcance pífio de 2m em movimento (COV_F 200 -> 1250)
             * e 8m parada (COV_S 800 -> 2000), dando cobertura real sem sair de perto do jogador. */
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_COVS, 0.28f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_COVS, 0.35f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_COVS, 0.22f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_COVF, 0.18f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_COVF, 0.25f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_COVF, 0.20f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_LOOP, 0.45f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_LOOP, 0.35f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_LOOP, 0.40f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_FIRE,       0.30f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_WPN_CHANGE, 1.00f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_O_COVF, 1250.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_I_COVF, 1050.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_O_COVS, 2000.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_I_COVS, 1800.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_O_COV, 250.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_I_COV, 165.0f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_REQ_RELOAD,    0.75f);
        } else if (cov >= 2) {
            /* Econômico: poupa munição com tiros cadenciados, alcance médio e mais faca/melee de perto. */
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_COVS, 0.45f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_COVS, 0.65f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_COVS, 0.14f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_COVF, 0.28f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_COVF, 0.45f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_COVF, 0.14f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_LOOP, 0.70f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_LOOP, 0.60f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_LOOP, 0.22f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_FIRE,       0.55f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_WPN_CHANGE, 1.20f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_O_COVF, 900.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_I_COVF, 750.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_O_COVS, 1600.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_WPN_RNG_I_COVS, 1400.0f);
            wrf32_g(self + RE5_NPC_OFF_RATE_ITEM_POOR_NORM, 0.35f);
            wrf32_g(self + RE5_NPC_OFF_POW_REQ_KNIFE,       0.65f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_O_COV, 240.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_I_COV, 160.0f);
        }
    } else {
        int asl = cfg->values[RE5_AI_OPT_ATTACK_MODE];
        if (asl == 1) {
            /* Rajadas Controladas: elimina o spray de 3.0s e impede fugir 16m sozinha (720/260cm). */
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_ASL,  0.22f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_ASL,  0.28f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_ASL,  0.20f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_LOOP, 0.35f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_LOOP, 0.35f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_LOOP, 0.45f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_FIRE,       0.30f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_WPN_CHANGE, 0.90f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_O_ASL, 720.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_I_ASL, 260.0f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_REQ_RELOAD,    0.65f);
        } else if (asl >= 2) {
            /* Assalto Total: agressiva, troca rápida de arma e rajadas disciplinadas (0.75s vs 3.0s). */
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_ASL,  0.14f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_ASL,  0.18f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_ASL,  0.26f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_HND_LOOP, 0.22f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_MCN_LOOP, 0.24f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_FIRE_BUR_LOOP, 0.75f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_FIRE,       0.18f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_NO_WPN_CHANGE, 0.70f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_O_ASL, 1050.0f);
            wrf32_g(self + RE5_NPC_OFF_DIST_PT_RANGE_I_ASL, 320.0f);
            wrf32_g(self + RE5_NPC_OFF_TIMER_REQ_RELOAD,    0.45f);
        }
    }
}

void re5_ai_apply_senemy(uint32_t senemy, const re5_ai_config *cfg)
{
    if (!senemy || !cfg) return;
    int aggro = cfg->values[RE5_AI_OPT_ENEMY_AGGRO];
    if (aggro <= 0) return;

    uint32_t slots = (aggro == 1) ? 5u : 8u;
    if (rd32(senemy + RE5_SENEMY_OFF_ATK_MAX_0) < slots) wr32(senemy + RE5_SENEMY_OFF_ATK_MAX_0, slots);
    if (rd32(senemy + RE5_SENEMY_OFF_ATK_MAX_1) < slots) wr32(senemy + RE5_SENEMY_OFF_ATK_MAX_1, slots);
    if (rd32(senemy + RE5_SENEMY_OFF_ATK_MAX_2) < slots) wr32(senemy + RE5_SENEMY_OFF_ATK_MAX_2, slots);
    if (aggro >= 2) {
        wr8(senemy + RE5_SENEMY_OFF_ARMY_WAIT_FLAG, 0u);
        wrf32_g(senemy + RE5_SENEMY_OFF_ARMY_WAIT_TIMER, 0.0f);
    }
}

void re5_ai_apply_emintel(uint32_t emintel, const re5_ai_config *cfg)
{
    if (!emintel || !cfg) return;
    int react = cfg->values[RE5_AI_OPT_ENEMY_REACT];
    if (react <= 0) return;

    if (rd8(emintel + RE5_EMINTEL_OFF_WAIT_FLAG) != 0) {
        if (react == 1) {
            int32_t f = (int32_t)rd32(emintel + RE5_EMINTEL_OFF_WAIT_FRAMES);
            if (f > 2) wr32(emintel + RE5_EMINTEL_OFF_WAIT_FRAMES, 2u);
        } else {
            wr8(emintel + RE5_EMINTEL_OFF_WAIT_FLAG, 0u);
            wr32(emintel + RE5_EMINTEL_OFF_WAIT_FRAMES, 0u);
        }
    }
}

/* ---- helpers para chamadas ao guest nos envoltórios ---- */

#define VA_GET_ENEMY_LOOK_JOINT  0x00CE0800u  /* cdecl(enemy) -> mLookJointNo (osso da cabeça) */
#define VA_INV_HAS_WEAPON_AMMO   0x00C4B990u  /* thiscall(inv, ammoId, 0) -> non-zero se tem arma */
#define VA_INV_FIND_ITEM_BY_ID   0x00C4B620u  /* thiscall(inv, itemId) -> cItem* ou NULL */
#define VA_INV_FIND_ITEM_EX      0x00C4B5D0u  /* thiscall(inv, itemId, 0) -> cItem* com qtd > 0 */
#define VA_INV_FIND_FREE_SLOT    0x00C4D590u  /* thiscall(inv, 0, maxSlots) -> slot ou 0xD */
#define VA_INV_GET_ITEM_COUNT    0x00C4BE00u  /* thiscall(inv, itemId) -> quantidade atual */
#define VA_INV_GET_ITEM_MAX      0x00C4BE70u  /* thiscall(inv, itemId) -> máximo da pilha */
#define VA_PLAYER_MAX_SLOTS      0x00B5C4D0u  /* thiscall(player) -> número de slots */
#define VA_NPC_TRY_ITEM_MIX      0x00CA7980u  /* thiscall(npcThink, force) -> bool */

/* IDs reais de itens de cura verificados na tabela 0x01146A00 / 0x00C4BB20 do re5dx9.clean.exe */
#define ITEM_EGG_WHITE           0x013Cu
#define ITEM_EGG_BROWN           0x013Du
#define ITEM_FIRST_AID_SPRAY     0x0304u
#define ITEM_HERB_GREEN          0x0305u
#define ITEM_HERB_RED            0x0306u

#define OFF_PLAYER_HP_CUR        0x1364u      /* int16: HP atual (1 = Dying) */
#define OFF_PLAYER_HP_MAX        0x1366u      /* int16: HP máximo (ex.: 1000) */
#define OFF_PLAYER_INV           0x21A0u      /* cItemManager dentro de uPlayer */
#define OFF_PLAYER_ACT_FLAGS     0x2D8Cu      /* bit 4 = mirando, bit 5 = evento/melee, bit 6 = escada */
#define OFF_PLAYER_IDX           0x2D9Cu      /* byte: índice do jogador (0..3) */
#define OFF_ENEMY_STAGGER_BY_PL  0x1D8Cu      /* byte[4]: 1 se inimigo atordoado para melee do jogador */
#define OFF_ITEM_SLOT_NO         0x0018u      /* slot dentro de cItem */

#define NPC_SD1_BIT_NO_SCAVENGE  (1u << 19)   /* 0x80000: setado quando o jogador anda; bloqueia caixas/itens */
#define NPC_STATE_HAND_AMMO      10u          /* PT_HAND_BL */

static uint32_t ai_guest_call(CPU *c, uint32_t va, uint32_t ecx, int argc, const uint32_t *argv)
{
    uint32_t saved_esp = c->esp;
    uint32_t saved_ecx = c->ecx;
    uint32_t saved_edx = c->edx;
    for (int i = argc - 1; i >= 0; i--) push32(c, argv[i]);
    push32(c, 0);
    c->ecx = ecx;
    re5_dispatch_host(c, va);   /* não dispatch direto: ver runtime.h */
    uint32_t ret = c->eax;
    c->esp = saved_esp;
    c->ecx = saved_ecx;
    c->edx = saved_edx;
    return ret;
}

static int inv_has_item(CPU *c, uint32_t inv_va, uint32_t item_id)
{
    uint32_t args[2] = {item_id, 0u};
    return ai_guest_call(c, VA_INV_FIND_ITEM_EX, inv_va, 2, args) != 0u;
}

static void capture_npc_snapshot(uint32_t self)
{
    if (!self) return;
    g_npc_snap_va = self;
    for (uint32_t i = 0; i < NPC_CONST_WORDS; i++)
        g_npc_snap[i] = rd32(self + i * 4u);
    g_npc_snap_valid = 1;
    g_hand_ammo_frames = 0;
    g_hand_ammo_cooldown = 0;
}

/* ---- envoltórios (config/wraps.txt) ---- */

/* 0x00CAC800: cPlIntelNpcThink::init(arg0, arg1, arg2) — thiscall, ret 0xC. */
RE5_LIFTED void re5_wrap_00CAC800(CPU *c, re5_lifted_fn orig)
{
    uint32_t self = c->ecx;
    orig(c);
    capture_npc_snapshot(self);
}

/* 0x00CBEF60: cPlIntelNpcThink::update() — thiscall, ret 0. */
RE5_LIFTED void re5_wrap_00CBEF60(CPU *c, re5_lifted_fn orig)
{
    uint32_t self = c->ecx;
    if (self) {
        if (!g_npc_snap_valid || g_npc_snap_va != self)
            capture_npc_snapshot(self);
        re5_ai_config cfg;
        re5_ai_get_config(&cfg);
        uint32_t mode = rd32(self + RE5_NPC_OFF_ATTACK_MODE);
        re5_ai_apply_npc_think(self, g_npc_snap, &cfg, mode);

        /* Clampa contadores dinâmicos herdados de frames anteriores para resposta imediata. */
        if (cfg.values[RE5_AI_OPT_MELEE] >= 1) {
            float cap = rdf32_g(self + RE5_NPC_OFF_TIMER_GRAPPLE_DISP);
            if (rdf32_g(self + RE5_NPC_OFF_TIMER_GRAPPLE_CUR) > cap)
                wrf32_g(self + RE5_NPC_OFF_TIMER_GRAPPLE_CUR, cap);
        }
        if (cfg.values[RE5_AI_OPT_LOOT] >= 1) {
            float cap = rdf32_g(self + RE5_NPC_OFF_TIMER_FIND_ITEM_GET);
            if (rdf32_g(self + RE5_NPC_OFF_TIMER_SEARCH_SUB) > cap)
                wrf32_g(self + RE5_NPC_OFF_TIMER_SEARCH_SUB, cap);
        }

        /* Atualiza watchdog de entrega de munição (Estado 10 = PT_HAND_BL). */
        if (g_hand_ammo_cooldown > 0u) g_hand_ammo_cooldown--;
        if (rd32(self + RE5_NPC_OFF_STATE_CUR) == NPC_STATE_HAND_AMMO) {
            if (++g_hand_ammo_frames > 120u) {
                g_hand_ammo_frames = 0u;
                g_hand_ammo_cooldown = 240u;
            }
        } else {
            g_hand_ammo_frames = 0u;
        }
    }
    orig(c);
}

/* 0x00CBE580: cPlIntelNpcThink::think() — thiscall, ret 0.
 * Em 0x00CB2006 (dentro de 0x00CB12E0), o jogo liga o bit 19 (0x80000) de NpcStatusSD1 (+0x518)
 * toda vez que o jogador dá qualquer passo, abortando imediatamente quebrar caixas e pegar itens!
 * Aqui limpamos esse bloqueio quando é seguro (sem ordem "Come On!"/"Wait", ninguém em Dying e perto). */
RE5_LIFTED void re5_wrap_00CBE580(CPU *c, re5_lifted_fn orig)
{
    uint32_t self = c->ecx;
    if (self) {
        re5_ai_config cfg;
        re5_ai_get_config(&cfg);
        int loot = cfg.values[RE5_AI_OPT_LOOT];
        if (loot >= 1) {
            uint32_t partner = rd32(self + RE5_NPC_OFF_PARTNER_PTR);
            uint32_t me = rd32(self + RE5_NPC_OFF_SELF_PLAYER_PTR);
            float max_dist = (loot >= 2) ? 1500.0f : 850.0f;
            if (partner && me &&
                rd8(self + RE5_NPC_OFF_OPE_COMEON) == 0u &&
                rd32(self + RE5_NPC_OFF_KEEP_MODE) != 2u &&
                (int16_t)rd16(partner + OFF_PLAYER_HP_CUR) > 1 &&
                (int16_t)rd16(me + OFF_PLAYER_HP_CUR) > 1 &&
                rdf32_g(self + RE5_NPC_OFF_PARTNER_DIST) <= max_dist) {
                uint32_t sd1 = rd32(self + RE5_NPC_OFF_STATUS_SD1);
                wr32(self + RE5_NPC_OFF_STATUS_SD1, sd1 & ~NPC_SD1_BIT_NO_SCAVENGE);
                if (!rd32(self + RE5_NPC_OFF_ENEMY_NEAR_PTR) &&
                    rdf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_CUR) > 0.20f) {
                    wrf32_g(self + RE5_NPC_OFF_TIMER_NO_ITEM_CUR, 0.20f);
                }
            }
        }
    }
    orig(c);
}

/* 0x00CA5FE0: cPlIntelNpcThink::getAimPoint(outPos, enemy, jointIdx, localOfs) — thiscall, ret 0x10.
 * Em AttackMode == 1, a função original sobrescreve jointIdx com 0 (centro do corpo/pelve).
 * Com Mira na Cabeça ativa, consulta mLookJointNo (0x00CE0800) e evita o clobber do AttackMode. */
RE5_LIFTED void re5_wrap_00CA5FE0(CPU *c, re5_lifted_fn orig)
{
    re5_ai_config cfg;
    re5_ai_get_config(&cfg);
    int headshot = cfg.values[RE5_AI_OPT_HEADSHOT];
    if (headshot <= 0) {
        orig(c);
        return;
    }

    uint32_t self = c->ecx;
    uint32_t sp = STACK_BASE(c) + c->esp;
    uint32_t enemy = rd32(sp + 8u);
    int use_head = (headshot >= 2) ? 1 : ((++g_aim_counter % 10u) < 7u);
    uint32_t saved_mode = self ? rd32(self + RE5_NPC_OFF_ATTACK_MODE) : 0u;
    int patched_mode = 0;

    if (use_head && self && enemy) {
        uint32_t args[1] = {enemy};
        uint32_t head_joint = ai_guest_call(c, VA_GET_ENEMY_LOOK_JOINT, 0u, 1, args);
        if (head_joint > 0u && head_joint < 0xFFu) {
            wr32(sp + 12u, head_joint);
            if (saved_mode == 1u) {
                wr32(self + RE5_NPC_OFF_ATTACK_MODE, 0u);
                patched_mode = 1;
            }
        }
    }

    orig(c);

    if (patched_mode)
        wr32(self + RE5_NPC_OFF_ATTACK_MODE, saved_mode);
}

/* 0x00CA60B0: cPlIntelNpcThink::shouldYieldGrapple(enemy) — thiscall, ret 4.
 * Retorno original verificado nos chamadores 0x00CB6797 e 0x00CB7D23:
 *   al = 1 -> BLOQUEIA a parceira (cede o golpe físico ao jogador).
 *   al = 0 -> LIBERA a parceira para avançar e aplicar golpe físico (TG_GRAPPLE). */
RE5_LIFTED void re5_wrap_00CA60B0(CPU *c, re5_lifted_fn orig)
{
    uint32_t self = c->ecx;
    uint32_t enemy = rd32(STACK_BASE(c) + c->esp + 4u);
    orig(c);

    /* Se já retornou 0 (liberado), nada a desbloquear. */
    if ((c->eax & 0xFFu) == 0u || !self || !enemy) return;

    re5_ai_config cfg;
    re5_ai_get_config(&cfg);
    if (cfg.values[RE5_AI_OPT_MELEE] < 2) return;

    /* Modo Combo Conjunto: se o inimigo está atordoado para golpe/combo com o jogador,
     * retorna al = 0 (LIBERA imediatamente) para a parceira emendar o golpe conjunto! */
    uint32_t partner = rd32(self + RE5_NPC_OFF_PARTNER_PTR);
    if (!partner) return;
    uint32_t pl_idx = rd8(partner + OFF_PLAYER_IDX);
    if (pl_idx < 4u && rd8(enemy + OFF_ENEMY_STAGGER_BY_PL + pl_idx) == 1u) {
        c->eax = (c->eax & ~0xFFu) | 0u;
    }
}

/* 0x00CA7980: cPlIntelNpcThink::tryItemMix(bool force) — thiscall, ret 4.
 * Mantém force=0 nas chamadas por frame de 0x00CBE580 para NUNCA pular a checagem de estado
 * livre (0x00C698B0 / 0x00C69BF0); a velocidade vem de TIMER_ITEM_MIX = 0.25s em apply_npc_think. */
RE5_LIFTED void re5_wrap_00CA7980(CPU *c, re5_lifted_fn orig)
{
    orig(c);
}

/* 0x00CB0F30: cPlIntelNpcThink::needsHeal(targetPlayer) — thiscall, ret 4.
 * Em vanilla (modo Cover, bit 31 de +0x518), retorna 1 já com < 50% de HP, fazendo MY_HEAL (allowOverheal=1)
 * gastar First Aid Spray (0x304) ou Erva V+V (0x309) à toa! */
RE5_LIFTED void re5_wrap_00CB0F30(CPU *c, re5_lifted_fn orig)
{
    uint32_t self = c->ecx;
    uint32_t target = rd32(STACK_BASE(c) + c->esp + 4u);
    orig(c);

    if ((c->eax & 0xFFu) == 0u || !self || !target) return;

    re5_ai_config cfg;
    re5_ai_get_config(&cfg);
    int smart_heal = cfg.values[RE5_AI_OPT_SMART_HEAL];
    int herb_mix = cfg.values[RE5_AI_OPT_HERB_MIX];
    if (smart_heal <= 0 && herb_mix <= 0) return;

    uint32_t me = rd32(self + RE5_NPC_OFF_SELF_PLAYER_PTR);
    if (!me) return;
    uint32_t my_inv = me + OFF_PLAYER_INV;

    /* Se tiver Erva Verde (0x305) + Vermelha (0x306) soltas e Misturar Ervas ativo, pede combinação segura. */
    int has_green = inv_has_item(c, my_inv, ITEM_HERB_GREEN);
    int has_red   = inv_has_item(c, my_inv, ITEM_HERB_RED);
    if (herb_mix >= 1 && has_green && has_red) {
        uint32_t mix_arg[1] = {0u};
        ai_guest_call(c, VA_NPC_TRY_ITEM_MIX, self, 1, mix_arg);
    }

    if (smart_heal <= 0) return;

    int16_t cur_hp = (int16_t)rd16(target + OFF_PLAYER_HP_CUR);
    int16_t max_hp = (int16_t)rd16(target + OFF_PLAYER_HP_MAX);
    if (cur_hp <= 1 || max_hp <= 0) return; /* Dying (HP=1): socorre sempre sem restrição! */

    float ratio = (float)cur_hp / (float)max_hp;
    float crit = (smart_heal >= 2) ? 0.24f : 0.30f;
    if (ratio <= crit) return; /* HP crítico: libera qualquer cura disponível (Spray / V+V). */

    /* Dano moderado (entre crit e 50%): no modo "Sem Desperdicio", só cura se tiver item leve
     * (Erva Verde avulsa sem Erva Vermelha esperando mistura, ou Ovo Branco/Marrom). */
    if (smart_heal == 1 && ratio <= 0.45f) {
        int loose_green = has_green && !(herb_mix >= 1 && has_red);
        if (loose_green || inv_has_item(c, my_inv, ITEM_EGG_WHITE) || inv_has_item(c, my_inv, ITEM_EGG_BROWN))
            return;
    }

    /* Caso contrário, segura o First Aid Spray / Erva V+V para quando o HP realmente baixar! */
    c->eax = (c->eax & ~0xFFu) | 0u;
}

/* 0x00CA77D0: cPlIntelNpcThink::findAmmoToHand() — thiscall, ret 0.
 * Devolve o slot de munição a entregar ao jogador, ou 0xD (nenhum). */
RE5_LIFTED void re5_wrap_00CA77D0(CPU *c, re5_lifted_fn orig)
{
    re5_ai_config cfg;
    re5_ai_get_config(&cfg);
    int mode = cfg.values[RE5_AI_OPT_HAND_AMMO];
    uint32_t self = c->ecx;
    if (mode <= 0 || !self) {
        orig(c);
        return;
    }

    /* Se o watchdog disparou (jogador ocupado/inalcançável por >2s), recua por ~4s para nunca travar. */
    if (g_hand_ammo_cooldown > 0u) {
        orig(c);
        c->eax = 0xDu;
        return;
    }

    uint32_t partner = rd32(self + RE5_NPC_OFF_PARTNER_PTR);
    uint32_t me = rd32(self + RE5_NPC_OFF_SELF_PLAYER_PTR);
    if (!partner || !me) {
        orig(c);
        return;
    }

    /* Só entrega munição proativamente quando:
     *   - Fora de combate imediato e sem caixa/item pendente para pegar primeiro;
     *   - Jogador vivo, perto (<= 3.0m) e livre (sem mirar, subir escada ou animação especial). */
    int safe_to_hand =
        rd32(self + RE5_NPC_OFF_TARGET_WEAPON_PTR) == 0u &&
        rd32(self + RE5_NPC_OFF_ENEMY_NEAR_PTR) == 0u &&
        rd32(self + RE5_NPC_OFF_OM_BREAK_PTR) == 0u &&
        rd32(self + RE5_NPC_OFF_ITEM_GET_PTR) == 0u &&
        (int16_t)rd16(partner + OFF_PLAYER_HP_CUR) > 1 &&
        (rd32(partner + OFF_PLAYER_ACT_FLAGS) & 0x70u) == 0u &&
        rdf32_g(self + RE5_NPC_OFF_PARTNER_DIST) <= 300.0f;

    if (!safe_to_hand) {
        orig(c);
        return;
    }

    uint32_t partner_inv = partner + OFF_PLAYER_INV;
    uint32_t my_inv = me + OFF_PLAYER_INV;
    static const uint32_t k_ammo_ids[4] = {0x201u, 0x202u, 0x203u, 0x204u};
    uint32_t saved_modes[4];

    for (int i = 0; i < 4; i++) {
        uint32_t off = RE5_NPC_OFF_HAND_BULLET_H + (uint32_t)i * 4u;
        saved_modes[i] = rd32(self + off);
        if (saved_modes[i] == 2u) continue;
        uint32_t a[2] = {k_ammo_ids[i], 0u};
        uint32_t pl_has_gun = ai_guest_call(c, VA_INV_HAS_WEAPON_AMMO, partner_inv, 2, a);
        uint32_t my_has_gun = ai_guest_call(c, VA_INV_HAS_WEAPON_AMMO, my_inv, 2, a);
        if (pl_has_gun && !my_has_gun)
            wr32(self + off, 1u);
    }

    orig(c);

    for (int i = 0; i < 4; i++)
        wr32(self + RE5_NPC_OFF_HAND_BULLET_H + (uint32_t)i * 4u, saved_modes[i]);

    /* Modo Proativo (+Magnum): se não achou nos 4 calibres padrão, checa munição de Magnum (0x205). */
    if (mode >= 2 && c->eax == 0xDu) {
        const uint32_t magnum_ammo = 0x205u;
        uint32_t a_gun[2] = {magnum_ammo, 0u};
        uint32_t pl_has_mag = ai_guest_call(c, VA_INV_HAS_WEAPON_AMMO, partner_inv, 2, a_gun);
        uint32_t my_has_mag = ai_guest_call(c, VA_INV_HAS_WEAPON_AMMO, my_inv, 2, a_gun);
        if (pl_has_mag && !my_has_mag) {
            uint32_t a_find[1] = {magnum_ammo};
            uint32_t item = ai_guest_call(c, VA_INV_FIND_ITEM_BY_ID, my_inv, 1, a_find);
            if (item) {
                uint32_t max_slots = ai_guest_call(c, VA_PLAYER_MAX_SLOTS, partner, 0, NULL);
                uint32_t a_free[2] = {0u, max_slots};
                uint32_t free_slot = ai_guest_call(c, VA_INV_FIND_FREE_SLOT, partner_inv, 2, a_free);
                uint32_t cur = ai_guest_call(c, VA_INV_GET_ITEM_COUNT, partner_inv, 1, a_find);
                uint32_t cap = ai_guest_call(c, VA_INV_GET_ITEM_MAX, partner_inv, 1, a_find);
                if (free_slot != 0xDu || (cap > 0u && cur < cap)) {
                    c->eax = rd32(item + OFF_ITEM_SLOT_NO);
                }
            }
        }
    }
}

/* 0x007B0C50: sEnemy::update() — thiscall, ret 0. */
RE5_LIFTED void re5_wrap_007B0C50(CPU *c, re5_lifted_fn orig)
{
    uint32_t senemy = c->ecx;
    orig(c);
    if (!senemy) return;
    re5_ai_config cfg;
    re5_ai_get_config(&cfg);
    re5_ai_apply_senemy(senemy, &cfg);
}

/* 0x00963290: uEmIntel::update() — thiscall, ret 0. */
RE5_LIFTED void re5_wrap_00963290(CPU *c, re5_lifted_fn orig)
{
    uint32_t emintel = c->ecx;
    if (emintel) {
        re5_ai_config cfg;
        re5_ai_get_config(&cfg);
        re5_ai_apply_emintel(emintel, &cfg);
    }
    orig(c);
}
