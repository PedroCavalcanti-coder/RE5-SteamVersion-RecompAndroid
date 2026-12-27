/*
 * port_tweaks.h - Ajustes de jogabilidade e visual do port (camera da Sheva,
 * personalizacao de mira/cor do laser e filtro de cor), controlados pelo menu
 * nativo "Ajustes do Port" e persistidos em [tweaks] do re5_port.ini.
 */
#ifndef RE5_PORT_TWEAKS_H
#define RE5_PORT_TWEAKS_H

#include <stdint.h>

typedef enum {
    RE5_SHEVA_CAM_ORIGINAL = 0, /* Esquerda (Original do RE5) */
    RE5_SHEVA_CAM_RIGHT    = 1, /* Direita (Padrao do Port, igual ao Chris) */
    RE5_SHEVA_CAM_COUNT
} re5_sheva_cam_t;

typedef enum {
    RE5_RETICLE_AUTO      = 0, /* Padrao do Jogo */
    RE5_RETICLE_LASER     = 1, /* Sempre Laser */
    RE5_RETICLE_CROSSHAIR = 2, /* Sempre Mira (Cruz) */
    RE5_RETICLE_HIDDEN    = 3, /* Oculta (Imersivo) */
    RE5_RETICLE_COUNT
} re5_reticle_mode_t;

typedef enum {
    RE5_LASER_COLOR_ORIGINAL = 0, /* Vermelho (Original) */
    RE5_LASER_COLOR_GREEN    = 1, /* Verde */
    RE5_LASER_COLOR_CYAN     = 2, /* Azul / Ciano */
    RE5_LASER_COLOR_YELLOW   = 3, /* Amarelo / Ouro */
    RE5_LASER_COLOR_PURPLE   = 4, /* Roxo / Neon */
    RE5_LASER_COLOR_WHITE    = 5, /* Branco */
    RE5_LASER_COLOR_RGB      = 6, /* Ciclo RGB */
    RE5_LASER_COLOR_COUNT
} re5_laser_color_t;

typedef enum {
    RE5_FILTER_ORIGINAL    = 0, /* Original do Jogo */
    RE5_FILTER_YELLOW      = 1, /* Filtro Amarelo */
    RE5_FILTER_CLEAN       = 2, /* Sem Filtro (Limpo) */
    RE5_FILTER_CLEAN_FULL  = 3, /* Sem Filtro (Total) */
    RE5_FILTER_COUNT
} re5_color_filter_t;

typedef struct {
    int camera_sheva; /* re5_sheva_cam_t (padrao = RE5_SHEVA_CAM_RIGHT) */
    int reticle_mode; /* re5_reticle_mode_t */
    int laser_color;  /* re5_laser_color_t */
    int color_filter; /* re5_color_filter_t */
} re5_port_tweaks_cfg;

/* Inicializa com os padroes do port (camera da Sheva na direita ativada). */
void re5_port_tweaks_defaults(re5_port_tweaks_cfg *cfg);

/* Carrega a configuracao da secao [tweaks] do re5_port.ini (ou padroes se ausente). */
void re5_port_tweaks_init(void);

/* Acesso a configuracao ativa em memoria. */
const re5_port_tweaks_cfg *re5_port_tweaks_get(void);
void re5_port_tweaks_set(const re5_port_tweaks_cfg *cfg);

/* Sincroniza a configuracao atual para a secao [tweaks] do port_config (nao grava disco sozinho). */
void re5_port_tweaks_sync_ini(void);

/* Calcula a cor RGB (0.0..1.0) para o modo de cor do laser e instante em ms. */
void re5_port_tweaks_laser_rgb(int color_mode, uint32_t time_ms, float out_rgb[3]);

#endif /* RE5_PORT_TWEAKS_H */
