/* android_sysmenu.h - linhas da tela de sistema do jogo no Android (usadas por menu_ext.c). */
#ifndef RE5_ANDROID_SYSMENU_H
#define RE5_ANDROID_SYSMENU_H

#define RE5_SYSMENU_FULLSCREEN 1    /* índice do FullScreen entre os 11 itens do jogo */
#define RE5_SYSMENU_ITEMS      10   /* os 11 menos ele */

/* Linha mostrada (0..9) -> item do jogo (0..10), pulando o FullScreen. */
static inline int re5_sysmenu_item(int v) { return v < RE5_SYSMENU_FULLSCREEN ? v : v + 1; }

#endif
