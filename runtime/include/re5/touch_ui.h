/*
 * touch_ui.h - sistema de toque nativo dentro do jogo (runtime/src/win32/touch_ui.c e
 * touch_ui_draw.c). Substitui a TouchControlsView do app Android: os dedos chegam pelo
 * SDL (SDL_FINGER*), a lógica (zonas, interruptores, câmera, menus) roda em C e os
 * controles são desenhados no Present, pelo IDirect3DDevice9, sem View por cima do jogo.
 *
 * Entrega ao jogo (decisão registrada em docs/STATUS.md): o estado vira o "controle de
 * toque" de re5/touch.h (usuário 0 do XInput) e o toque direto em menus vira o cursor/
 * clique do mouse. Nada de dispositivo falso novo.
 *
 * Unidade de espaço da lógica: "alturas de tela" (1,0 = altura inteira); x = nx * aspecto.
 * Os controles têm tamanho em dp de referência (altura da tela de referência = 411 dp), então
 * o layout é o mesmo da TouchControlsView em qualquer resolução.
 */
#ifndef RE5_TOUCH_UI_H
#define RE5_TOUCH_UI_H

#include <stdint.h>

#include "re5/lan_menu.h"   /* re5_lan_vtx: mesmo formato XYZRHW | DIFFUSE */

struct IDirect3DDevice9;

enum { RE5_TUI_DOWN = 0, RE5_TUI_MOVE = 1, RE5_TUI_UP = 2, RE5_TUI_CANCEL = 3 };

/* Controles (a ordem é a do desenho e a dos ids do arquivo de layout). */
enum {
    RE5_TUI_DPAD, RE5_TUI_STICK, RE5_TUI_FIRE, RE5_TUI_PARTNER, RE5_TUI_INVENTORY, RE5_TUI_MAP,
    RE5_TUI_ACTION, RE5_TUI_KNIFE, RE5_TUI_AIM, RE5_TUI_RELOAD, RE5_TUI_RUN, RE5_TUI_SWITCH,
    RE5_TUI_PAUSE, RE5_TUI_MENU_BACK, RE5_TUI_MENU_OK, RE5_TUI_QTURN, RE5_TUI_COUNT
};

/* 1 se o toque nativo está ligado: padrão no Android, desligado por RE5_TOUCH_JAVA=1 ou
 * RE5_NO_TOUCH=1; no PC só com RE5_TOUCH_NATIVE=1. Lê o ambiente uma vez. */
int  re5_touch_ui_enabled(void);

/* Zera o estado, volta ao layout padrão e opções padrão. (Os testes chamam direto.) */
void re5_tui_reset(void);
/* Lê o arquivo de layout/opções (linhas "chave=valor", ver touch_ui.c). 0 = arquivo ausente. */
int  re5_tui_load(const char *path);
/* Solta os dedos, volta ao padrão e relê o arquivo (o app salvou outro layout). 0 = arquivo ausente. */
int  re5_tui_apply_file(const char *path);
/* Painel lateral do app aberto (1) ou fechado (0): aberto, solta tudo e ignora toques novos. */
void re5_tui_set_panel(int open);

/* Contexto da tela: aspecto (largura/altura da janela) e se o jogo está em partida (cursor
 * escondido) ou em menu. Trocar de contexto solta o que só existe no outro. */
void re5_tui_set_aspect(float aspect);
void re5_tui_set_gameplay(int gameplay, uint32_t ms);
/* Dispositivo ativo (re5_input_source): só esconde os botões com controle/teclado físico em uso se
 * "hide_with_pad" estiver ligado (padrão: desligado, os controles ficam sempre visíveis); o primeiro
 * dedo os traz de volta. */
void re5_tui_set_source(int source);

/* Um dedo: id do SDL, posição normalizada (0..1 da janela), tempo em ms. */
void re5_tui_finger(int action, int64_t id, float nx, float ny, uint32_t ms);
/* Uma vez por quadro: câmera, tiro rápido, recarga e envio do estado ao runtime. */
void re5_tui_tick(uint32_t ms);

/* Triângulos dos controles num back buffer w x h. Devolve o nº de vértices (múltiplo de 3);
 * out NULL só conta. Zero alocação. Com o mesmo estado visual e o mesmo vetor `out`, devolve o
 * resultado do quadro anterior sem regerar (o vetor tem que ficar intacto entre as chamadas). */
uint32_t re5_tui_build(float w, float h, re5_lan_vtx *out, uint32_t max);
/* Quantas vezes o vetor foi mesmo regerado (para os testes de custo). */
uint32_t re5_tui_stat_rebuilds(void);

/* Estado para os testes. */
typedef struct {
    int      visible;                 /* controle desenhado agora */
    float    x, y, size;              /* centro (fração da tela) e diâmetro (alturas) */
    int      down, latched;
} re5_tui_info;
void re5_tui_info_get(int ctl, re5_tui_info *out);
int  re5_tui_inventory_mode(void);

/* Opções (arquivo de layout). */
void re5_tui_set_option(const char *key, float value);

/* SDL: um evento do laço do user32. 1 = era toque e foi tratado aqui. */
union SDL_Event;
int  re5_touch_ui_event(const union SDL_Event *e);
/* No Present (thread de render): tick, contexto e desenho. Não faz nada com o toque nativo desligado. */
void re5_touch_ui_draw(struct IDirect3DDevice9 *dev);
/* Antes do IDirect3DDevice9::Reset (e ao destruir o device): solta o que o desenho guarda no device. */
void re5_touch_ui_device_release(struct IDirect3DDevice9 *dev);

#endif /* RE5_TOUCH_UI_H */
