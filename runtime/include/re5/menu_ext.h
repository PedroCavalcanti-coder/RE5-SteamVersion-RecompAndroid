/*
 * menu_ext.h - integração nativa de 3 frentes nos menus do Resident Evil 5:
 *   1. Opções de IA ("IA Avancada" no menu Opções -> tela dedicada no layout nativo top30)
 *   2. Rede / Multiplayer ("Multiplayer LAN" no menu Opções -> tela dedicada top30 com edição inline de Nome e IP)
 *   3. Gráficos do Port e CPU (estendendo a lista nativa de "System Settings" / uIdOption06 sem redundância)
 *
 * RE5_MENU_EXT=0 desliga todas as extensões de menu e restaura o comportamento original.
 */
#ifndef RE5_MENU_EXT_H
#define RE5_MENU_EXT_H

#include <stddef.h>
#include <stdint.h>

#define RE5_MX_ORIG_ITEMS 11   /* uIdOption06 original tem 11 itens (0..10) */

typedef struct {
    const char *key;        /* chave de persistência */
    const char *label;      /* rótulo na coluna esquerda */
    const char *desc;       /* descrição na faixa inferior */
    int nvalues;
    const char *values[8];
} re5_mx_option;

/* ---- 1. API das opções de IA (delegada a re5/ai_mod.h) ---- */
int re5_menu_ext_count(void);
const re5_mx_option *re5_menu_ext_option(int row);
int re5_menu_ext_get(int row);
int re5_menu_ext_set(int row, int value);
int re5_menu_ext_adjust(int row, int dir);
uint32_t re5_menu_ext_arrows(int row);
void re5_menu_ext_reset(void);

/* ---- 2. API das opções do Port (Gráficos + FSR + Renderizador + CPU) em System Settings ---- */
typedef enum {
    RE5_SYS_OPT_RENDERER = 0,    /* Renderizador: DXVK / Vulkan 1.1 / DirectX 9 (topo da lista; reiniciar) */
    RE5_SYS_OPT_FSR,             /* FSR 1.0: Desligado / Qualidade / Equilibrado / Performance (ao vivo no vk2) */
    RE5_SYS_OPT_FSR_SHARP,       /* Nitidez RCAS do FSR 1.0 (ao vivo no vk2) */
    RE5_SYS_OPT_LATENCY,         /* Quadros em voo no Vulkan 1.1 (ao vivo no vk2) */
    RE5_SYS_OPT_PRECOMPILE,      /* Pré-compilação de shaders no Vulkan 1.1 (reiniciar) */
    RE5_SYS_OPT_CPU_LOCK,        /* Modo paralelo da CPU: HLE / Global (reiniciar) */
    RE5_SYS_OPT_CPU_THREADS,     /* Threads de trabalho (CPU.JobThread 1..8, reiniciar) */
    RE5_SYS_OPT_CACHE_CLEAR,     /* Ação: limpar caches de shaders/pipelines imediatamente */
    RE5_SYS_OPT_COUNT
} re5_sys_opt_id;

int re5_sys_ext_count(void);
const re5_mx_option *re5_sys_ext_option(int row);
int re5_sys_ext_get(int row);
int re5_sys_ext_set(int row, int value);
int re5_sys_ext_adjust(int row, int dir);
uint32_t re5_sys_ext_arrows(int row);
void re5_sys_ext_reset(void);

/* ---- 3. API do painel nativo de Rede / Multiplayer LAN + edição de texto inline (SDL) ---- */
typedef enum {
    RE5_NET_OPT_ENABLED = 0,     /* Multiplayer LAN: Ligado / Desligado (RE5_LAN_OFF, reiniciar) */
    RE5_NET_OPT_NAME,            /* Nome do Jogador (edição inline -> re5_lan.ini ao vivo) */
    RE5_NET_OPT_COUNTRY,         /* País / Bandeira (58 países -> re5_lan.ini ao vivo) */
    RE5_NET_OPT_HOSTS,           /* IP do Host Direto (edição inline -> busca unicast ao vivo) */
    RE5_NET_OPT_AUTO_ACCEPT,     /* Aceitar Entrada: Perguntar (F10/F11) / Automático */
#if defined(__ANDROID__)
    RE5_NET_OPT_BLUETOOTH,       /* Conexão Bluetooth: Ligado / Desligado (RE5_BT_OFF, reiniciar) */
#endif
    RE5_NET_OPT_STATUS,          /* Somente leitura: Meu ID / IP local / status da sala e ping */
    RE5_NET_OPT_COUNT
} re5_net_opt_id;

int re5_net_ext_count(void);
const char *re5_net_ext_label(int row);
void re5_net_ext_value(int row, char *out, size_t cap);
void re5_net_ext_desc(int row, char *out, size_t cap);
uint32_t re5_net_ext_arrows(int row);
int re5_net_ext_adjust(int row, int dir);
int re5_net_ext_activate(int row);      /* Enter / clique na linha (abre ou confirma edição inline) */
int re5_net_ext_is_editing(void);
void re5_net_ext_cancel_edit(void);
void re5_net_ext_reset(void);

/* ---- 4. API do painel nativo "Ajustes do Port" (camera da Sheva, mira/laser e filtro de cor) ---- */
typedef enum {
    RE5_TWK_OPT_SHEVA_CAM = 0,   /* Camera da Sheva: Esquerda (Original) / Direita (Padrao) */
    RE5_TWK_OPT_RETICLE_MODE,    /* Tipo de Mira: Padrao / Sempre Laser / Sempre Mira / Oculta */
    RE5_TWK_OPT_LASER_COLOR,     /* Cor do Laser: Vermelho / Verde / Azul / Amarelo / Roxo / Branco / RGB */
    RE5_TWK_OPT_COLOR_FILTER,    /* Filtro de Cor: Original / Filtro Amarelo / Sem Filtro / Sem Filtro Total */
    RE5_TWK_OPT_COUNT
} re5_tweaks_opt_id;

int re5_tweaks_ext_count(void);
const re5_mx_option *re5_tweaks_ext_option(int row);
int re5_tweaks_ext_get(int row);
int re5_tweaks_ext_set(int row, int value);
int re5_tweaks_ext_adjust(int row, int dir);
uint32_t re5_tweaks_ext_arrows(int row);
void re5_tweaks_ext_reset(void);

/* Consome eventos SDL (SDL_KEYDOWN / SDL_KEYUP / SDL_TEXTINPUT) enquanto um campo de texto
 * (Nome ou IP) está sendo digitado no menu nativo Multiplayer LAN. Devolve 1 se consumiu. */
int re5_menu_ext_sdl_event(const void *sdl_event);

/* Máscaras de botão mantido (0x009E3480) para esquerda/direita. */
#define RE5_MX_PAD_RIGHT 0x20020u
#define RE5_MX_PAD_LEFT  0x80080u

#endif /* RE5_MENU_EXT_H */
