/*
 * ai_mod.h - melhorias configuráveis de IA da parceira (cPlIntelNpcThink) e dos inimigos
 * (uEmIntel / sEnemy), integradas ao menu nativo do jogo (re5/menu_ext.h) e persistidas na
 * seção [ai] do re5_port.ini (re5/port_config.h).
 *
 * Todas as alterações atuam por envoltórios em config/wraps.txt (L_<VA> -> re5_wrap_<VA>).
 * Com o perfil em "Original" (ou RE5_AI_MOD=0), as constantes originais do jogo são restauradas
 * byte a byte e nenhuma lógica é alterada.
 */
#ifndef RE5_AI_MOD_H
#define RE5_AI_MOD_H

#include <stdint.h>

typedef enum {
    RE5_AI_OPT_PRESET = 0,       /* 0 Original, 1 Inteligente, 2 Tatico, 3 Personalizado */
    RE5_AI_OPT_HEADSHOT,         /* 0 Original, 1 Frequente, 2 Prioridade */
    RE5_AI_OPT_MELEE,            /* 0 Original, 1 Ativo, 2 Combo Conjunto */
    RE5_AI_OPT_HERB_MIX,         /* 0 Original, 1 Auto (V+V) */
    RE5_AI_OPT_SMART_HEAL,       /* 0 Original, 1 Sem Desperdicio, 2 So Critico */
    RE5_AI_OPT_LOOT,             /* 0 Original, 1 Por Perto, 2 Vasculhar Tudo */
    RE5_AI_OPT_HAND_AMMO,        /* 0 Original, 1 Armas Jogador, 2 Proativo+Magnum */
    RE5_AI_OPT_POSITIONING,      /* 0 Original, 1 Flanco Limpo, 2 Flanco+Esquiva */
    RE5_AI_OPT_COVER_MODE,       /* 0 Original, 1 Suporte Preciso, 2 Economico */
    RE5_AI_OPT_ATTACK_MODE,      /* 0 Original, 1 Rajada Curta, 2 Assalto Total */
    RE5_AI_OPT_ENEMY_AGGRO,      /* 0 Original, 1 Agressivo, 2 Horda */
    RE5_AI_OPT_ENEMY_REACT,      /* 0 Original, 1 Rapida, 2 Instantanea */
    RE5_AI_OPT_COUNT
} re5_ai_option_id;

typedef enum {
    RE5_AI_PRESET_ORIGINAL = 0,
    RE5_AI_PRESET_SMART    = 1,
    RE5_AI_PRESET_TACTICAL = 2,
    RE5_AI_PRESET_CUSTOM   = 3,
} re5_ai_preset_id;

typedef struct {
    const char *key;             /* chave em [ai] do re5_port.ini */
    const char *label;           /* ASCII puro para fonte nativa do RE5 (0x00A17500) */
    const char *desc;            /* linha de ajuda embaixo no menu nativo (ASCII puro) */
    int nvalues;
    const char *values[4];
} re5_ai_option_desc;

typedef struct {
    int values[RE5_AI_OPT_COUNT];
} re5_ai_config;

/* Metadados das opções para o menu nativo (menu_ext.c). */
int re5_ai_option_count(void);
const re5_ai_option_desc *re5_ai_option_info(int opt);

/* Leitura e escrita de cada opção (persiste automaticamente em [ai] do re5_port.ini).
 * Mudar RE5_AI_OPT_PRESET para 0/1/2 aplica todos os valores do perfil.
 * Mudar qualquer opção individual atualiza o perfil para Personalizado (ou Original se tudo = 0). */
int re5_ai_get(int opt);
int re5_ai_set(int opt, int value);
int re5_ai_adjust(int opt, int dir);
uint32_t re5_ai_arrows(int opt);

/* Cópia atômica da configuração ativa (com RE5_AI_MOD=0 devolve tudo zerado). */
void re5_ai_get_config(re5_ai_config *out);

/* 1 se alguma melhoria da parceira ou dos inimigos está ativa. */
int re5_ai_partner_active(const re5_ai_config *cfg);
int re5_ai_enemy_active(const re5_ai_config *cfg);

/* Esquece o estado carregado e o snapshot da parceira (usado nos testes unitários). */
void re5_ai_reset(void);

/* Offsets verificados na tabela de reflexão de cPlIntelNpcThink em re5dx9.clean.exe. */
#define RE5_NPC_CONST_BYTES              0x470u
#define RE5_NPC_OFF_TIMER_TRACE_HITCK    0x004u
#define RE5_NPC_OFF_TIMER_TRACE_PATH     0x008u
#define RE5_NPC_OFF_TIMER_AIM_JOINT      0x020u
#define RE5_NPC_OFF_TIMER_SIGHT_COV_S    0x02Cu
#define RE5_NPC_OFF_TIMER_SIGHT_COV_F    0x030u
#define RE5_NPC_OFF_TIMER_SIGHT_ASL      0x034u
#define RE5_NPC_OFF_TIMER_SIGHT_DIR      0x038u
#define RE5_NPC_OFF_TIMER_SIGHT_RIFLE    0x03Cu
#define RE5_NPC_OFF_TIMER_FIRE_HND_COVS  0x044u
#define RE5_NPC_OFF_TIMER_FIRE_MCN_COVS  0x048u
#define RE5_NPC_OFF_TIMER_FIRE_BUR_COVS  0x04Cu
#define RE5_NPC_OFF_TIMER_FIRE_HND_COVF  0x050u
#define RE5_NPC_OFF_TIMER_FIRE_MCN_COVF  0x054u
#define RE5_NPC_OFF_TIMER_FIRE_BUR_COVF  0x058u
#define RE5_NPC_OFF_TIMER_FIRE_HND_ASL   0x05Cu
#define RE5_NPC_OFF_TIMER_FIRE_MCN_ASL   0x060u
#define RE5_NPC_OFF_TIMER_FIRE_BUR_ASL   0x064u
#define RE5_NPC_OFF_TIMER_FIRE_HND_LOOP  0x074u
#define RE5_NPC_OFF_TIMER_FIRE_MCN_LOOP  0x078u
#define RE5_NPC_OFF_TIMER_FIRE_BUR_LOOP  0x07Cu
#define RE5_NPC_OFF_TIMER_NO_FIRE        0x094u
#define RE5_NPC_OFF_TIMER_NO_WPN_CHANGE  0x098u
#define RE5_NPC_OFF_TIMER_DYING_S        0x0B4u
#define RE5_NPC_OFF_TIMER_DYING_F        0x0B8u
#define RE5_NPC_OFF_TIMER_HELP_S         0x0BCu
#define RE5_NPC_OFF_TIMER_HELP_F         0x0C0u
#define RE5_NPC_OFF_TIMER_NO_FIND_GOAL   0x0C4u
#define RE5_NPC_OFF_TIMER_ITEM_MIX       0x0C8u
#define RE5_NPC_OFF_TIMER_FIND_OM_BREAK  0x0D4u
#define RE5_NPC_OFF_TIMER_FIND_ITEM_GET  0x0D8u
#define RE5_NPC_OFF_TIMER_FIND_GRAPPLE   0x0DCu
#define RE5_NPC_OFF_TIMER_REQ_RELOAD     0x0E8u
#define RE5_NPC_OFF_TIMER_NO_ITEM_ROOM   0x0FCu
#define RE5_NPC_OFF_TIMER_NO_ITEM_EVENT  0x100u
#define RE5_NPC_OFF_TIMER_NO_ITEM_HIDE   0x104u
#define RE5_NPC_OFF_TIMER_HIDE_ATK_END   0x10Cu
#define RE5_NPC_OFF_TIMER_SIDE_FAR       0x11Cu
#define RE5_NPC_OFF_TIMER_SIDE_DIR_NORM  0x120u
#define RE5_NPC_OFF_TIMER_SIDE_DIR_BTL   0x124u
#define RE5_NPC_OFF_TIMER_AWAY           0x134u
#define RE5_NPC_OFF_TIMER_GRAPPLE_DISP   0x140u
#define RE5_NPC_OFF_TIMER_THINK_HAMARI   0x150u
#define RE5_NPC_OFF_DIST_PARTNER_SIDE    0x194u
#define RE5_NPC_OFF_DIST_PT_RANGE_O_COV  0x1F0u
#define RE5_NPC_OFF_DIST_PT_RANGE_I_COV  0x1F4u
#define RE5_NPC_OFF_DIST_PT_RANGE_O_ASL  0x1F8u
#define RE5_NPC_OFF_DIST_PT_RANGE_I_ASL  0x1FCu
#define RE5_NPC_OFF_DIST_ACT_NEAR_O_COV  0x220u
#define RE5_NPC_OFF_DIST_ACT_NEAR_I_COV  0x224u
#define RE5_NPC_OFF_DIST_ACT_NEAR_O_ASL  0x228u
#define RE5_NPC_OFF_DIST_ACT_NEAR_I_ASL  0x22Cu
#define RE5_NPC_OFF_DIST_WPN_RNG_O_COVF  0x240u
#define RE5_NPC_OFF_DIST_WPN_RNG_I_COVF  0x244u
#define RE5_NPC_OFF_DIST_WPN_RNG_O_COVS  0x248u
#define RE5_NPC_OFF_DIST_WPN_RNG_I_COVS  0x24Cu
#define RE5_NPC_OFF_DIST_TGT_AWAY_O      0x298u
#define RE5_NPC_OFF_DIST_TGT_AWAY_I      0x29Cu
#define RE5_NPC_OFF_DIST_NO_ITEM_O       0x2ECu
#define RE5_NPC_OFF_DIST_NO_ITEM_I       0x2F0u
#define RE5_NPC_OFF_DIST_NO_ITEM_NEAR    0x2F4u
#define RE5_NPC_OFF_DIST_GRAPPLE_NEAR_N  0x304u
#define RE5_NPC_OFF_DIST_GRAPPLE_NEAR_F  0x308u
#define RE5_NPC_OFF_ANG_NO_ITEM_GET      0x31Cu
#define RE5_NPC_OFF_NUM_NO_GRAPPLE       0x334u
#define RE5_NPC_OFF_HATE_HELP_PARTNER    0x344u
#define RE5_NPC_OFF_RAND_AIM_BASE        0x348u
#define RE5_NPC_OFF_RAND_AIM_ADD         0x34Cu
#define RE5_NPC_OFF_RATE_ITEM_POOR_NORM  0x350u
#define RE5_NPC_OFF_RATE_ITEM_POOR_CARE  0x354u
#define RE5_NPC_OFF_POW_REQ_WEAPON       0x360u
#define RE5_NPC_OFF_POW_REQ_KNIFE        0x364u
#define RE5_NPC_OFF_OFS_READY_FRONT_X    0x380u
#define RE5_NPC_OFF_OFS_READY_FRONT_Z    0x388u
#define RE5_NPC_OFF_OFS_READY_SIDE_X     0x390u
#define RE5_NPC_OFF_OFS_READY_SIDE_Z     0x398u
#define RE5_NPC_OFF_OFS_FOLLOW_COV_X     0x410u
#define RE5_NPC_OFF_OFS_FOLLOW_COV_Z     0x418u

/* Campos dinâmicos de execução de cPlIntelNpcThink (>= +0x470). */
#define RE5_NPC_OFF_PARTNER_PTR          0x470u
#define RE5_NPC_OFF_TARGET_WEAPON_PTR    0x474u
#define RE5_NPC_OFF_ENEMY_NEAR_PTR       0x488u
#define RE5_NPC_OFF_OM_BREAK_PTR         0x49Cu
#define RE5_NPC_OFF_ITEM_GET_PTR         0x4A0u
#define RE5_NPC_OFF_STATUS               0x514u
#define RE5_NPC_OFF_STATUS_SD1           0x518u
#define RE5_NPC_OFF_STATE_CUR            0x54Cu
#define RE5_NPC_OFF_OPE_COMEON           0x564u
#define RE5_NPC_OFF_ATTACK_MODE          0x568u
#define RE5_NPC_OFF_KEEP_MODE            0x56Cu
#define RE5_NPC_OFF_PARTNER_DIST         0x670u
#define RE5_NPC_OFF_TIMER_SEARCH_SUB     0x774u
#define RE5_NPC_OFF_TIMER_NO_ITEM_CUR    0x7E0u
#define RE5_NPC_OFF_TIMER_GRAPPLE_CUR    0x808u
#define RE5_NPC_OFF_HAND_BULLET_H        0x864u
#define RE5_NPC_OFF_SELF_PLAYER_PTR      0x878u

/* Offsets relevantes de sEnemy e uEmIntel. */
#define RE5_SENEMY_OFF_ATK_MAX_0         0x09Cu
#define RE5_SENEMY_OFF_ATK_MAX_1         0x0A8u
#define RE5_SENEMY_OFF_ATK_MAX_2         0x0B4u
#define RE5_SENEMY_OFF_ARMY_WAIT_FLAG    0x0D8u
#define RE5_SENEMY_OFF_ARMY_WAIT_TIMER   0x0DCu

#define RE5_EMINTEL_OFF_WAIT_FLAG        0x270u
#define RE5_EMINTEL_OFF_WAIT_FRAMES      0x274u

/* Aplicadores puros em memória do guest (também exercitados por tests/unit/test_ai_mod.c). */
void re5_ai_apply_npc_think(uint32_t self_va, const uint32_t *orig_consts,
                            const re5_ai_config *cfg, uint32_t attack_mode);
void re5_ai_apply_senemy(uint32_t senemy_va, const re5_ai_config *cfg);
void re5_ai_apply_emintel(uint32_t emintel_va, const re5_ai_config *cfg);

#endif /* RE5_AI_MOD_H */
