/* test_port_tweaks.c - testa os ajustes do port (camera da Sheva, mira/laser e filtro de cor). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "re5/menu_ext.h"
#include "re5/port_config.h"
#include "re5/port_tweaks.h"

int main(void)
{
    re5_port_reset();
    re5_port_tweaks_init();

    /* 1. Camera da Sheva deve vir na Direita (ativada por padrao) */
    const re5_port_tweaks_cfg *cfg = re5_port_tweaks_get();
    assert(cfg->camera_sheva == RE5_SHEVA_CAM_RIGHT);
    assert(cfg->reticle_mode == RE5_RETICLE_AUTO);
    assert(cfg->laser_color == RE5_LASER_COLOR_ORIGINAL);
    assert(cfg->color_filter == RE5_FILTER_ORIGINAL);

    /* 2. Menu nativo "Ajustes do Port" expoe os 4 itens corretamente */
    assert(re5_tweaks_ext_count() == RE5_TWK_OPT_COUNT);
    assert(re5_tweaks_ext_get(RE5_TWK_OPT_SHEVA_CAM) == RE5_SHEVA_CAM_RIGHT);
    assert(re5_tweaks_ext_arrows(RE5_TWK_OPT_SHEVA_CAM) == 1u); /* pode voltar para Esquerda (Original) */

    /* Troca camera da Sheva para Esquerda (Original) e volta para Direita */
    assert(re5_tweaks_ext_adjust(RE5_TWK_OPT_SHEVA_CAM, -1) == 1);
    assert(re5_tweaks_ext_get(RE5_TWK_OPT_SHEVA_CAM) == RE5_SHEVA_CAM_ORIGINAL);
    assert(re5_port_get_int("tweaks", "camera_sheva", -1) == RE5_SHEVA_CAM_ORIGINAL);

    assert(re5_tweaks_ext_adjust(RE5_TWK_OPT_SHEVA_CAM, 1) == 1);
    assert(re5_tweaks_ext_get(RE5_TWK_OPT_SHEVA_CAM) == RE5_SHEVA_CAM_RIGHT);

    /* 3. Tipo de Mira, Cor do Laser e Filtro Amarelo */
    assert(re5_tweaks_ext_set(RE5_TWK_OPT_RETICLE_MODE, RE5_RETICLE_LASER) == 1);
    assert(re5_tweaks_ext_set(RE5_TWK_OPT_LASER_COLOR, RE5_LASER_COLOR_RGB) == 1);
    assert(re5_tweaks_ext_set(RE5_TWK_OPT_COLOR_FILTER, RE5_FILTER_YELLOW) == 1);
    assert(re5_port_get_int("tweaks", "reticle_mode", -1) == RE5_RETICLE_LASER);
    assert(re5_port_get_int("tweaks", "laser_color", -1) == RE5_LASER_COLOR_RGB);
    assert(re5_port_get_int("tweaks", "color_filter", -1) == RE5_FILTER_YELLOW);

    /* 4. Calculo de cor RGB do laser */
    float rgb[3];
    re5_port_tweaks_laser_rgb(RE5_LASER_COLOR_GREEN, 0, rgb);
    assert(rgb[1] > 0.9f && rgb[0] < 0.2f);
    re5_port_tweaks_laser_rgb(RE5_LASER_COLOR_YELLOW, 0, rgb);
    assert(rgb[0] > 0.9f && rgb[1] > 0.8f && rgb[2] < 0.2f);
    re5_port_tweaks_laser_rgb(RE5_LASER_COLOR_RGB, 2000u, rgb); /* 120 graus -> verde puro */
    assert(fabsf(rgb[1] - 1.0f) < 0.05f && rgb[0] < 0.05f);

    printf("test_port_tweaks: OK\n");
    return 0;
}
