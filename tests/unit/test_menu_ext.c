/* Testes unitários das 3 frentes de menu nativo (re5/menu_ext.h):
 *   1. IA Avançada (re5_menu_ext_*)
 *   2. Gráficos do Port + FSR + Renderizador + CPU no System Settings (re5_sys_ext_*)
 *   3. Multiplayer LAN + edição inline de Nome e IP via eventos SDL (re5_net_ext_*)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>

#include "check.h"
#include "re5/ai_mod.h"
#include "re5/menu_ext.h"
#include "re5/port_config.h"
#include "re5/runtime.h"
#include "re5/steam_lan.h"

const re5_func_entry re5_lifted_table[1] = {{0u, 0}};
const uint32_t re5_lifted_count = 0;

static void send_text(const char *s)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = SDL_TEXTINPUT;
    snprintf(ev.text.text, sizeof ev.text.text, "%s", s);
    CHECK(re5_menu_ext_sdl_event(&ev) == 1);
}

static void send_key(SDL_Scancode sc)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = SDL_KEYDOWN;
    ev.key.keysym.scancode = sc;
    CHECK(re5_menu_ext_sdl_event(&ev) == 1);
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "test_menu_ext.ini";
    const char *lan_path = "test_menu_ext_lan.ini";
    remove(path);
    remove(lan_path);
#if defined(_WIN32)
    _putenv_s("RE5_LAN_CONFIG", lan_path);
#else
    setenv("RE5_LAN_CONFIG", lan_path, 1);
#endif

    re5_port_load(path);
    re5_menu_ext_reset();
    re5_sys_ext_reset();
    re5_net_ext_reset();

    /* ---- 1. Opções de IA ---- */
    CHECK(re5_menu_ext_count() == RE5_AI_OPT_COUNT);
    const re5_mx_option *o = re5_menu_ext_option(0);
    CHECK(o != NULL && o->nvalues == 4 && !strcmp(o->key, "preset"));
    CHECK(re5_menu_ext_option(-1) == NULL && re5_menu_ext_option(re5_menu_ext_count()) == NULL);

    CHECK_EQ_U32(re5_menu_ext_get(0), 0);
    CHECK_EQ_U32(re5_menu_ext_arrows(0), 2);
    CHECK(re5_menu_ext_adjust(0, -1) == 0);
    CHECK(re5_menu_ext_adjust(0, +1) == 1);
    CHECK_EQ_U32(re5_menu_ext_get(0), 1);
    CHECK_EQ_U32(re5_menu_ext_arrows(0), 3);
    CHECK_EQ_U32(re5_menu_ext_get(RE5_AI_OPT_HEADSHOT), 2);
    CHECK_EQ_U32(re5_menu_ext_get(RE5_AI_OPT_HERB_MIX), 1);
    CHECK(re5_menu_ext_set(0, 3) == 1);
    CHECK_EQ_U32(re5_menu_ext_arrows(0), 1);
    CHECK(re5_menu_ext_adjust(0, +1) == 0);

    CHECK(re5_menu_ext_set(RE5_AI_OPT_HERB_MIX, 0) == 1);
    CHECK(!strcmp(re5_port_get("ai", "partner_herb_mix"), "0"));

    /* ---- 2. Opções do Port (Renderizador no topo + FSR/Latência ao vivo + CPU) ---- */
    CHECK(re5_sys_ext_count() == RE5_SYS_OPT_COUNT);
    CHECK(RE5_SYS_OPT_RENDERER == 0);
    CHECK(re5_sys_ext_set(RE5_SYS_OPT_RENDERER, 1) == 1);     /* vk2 (Windows) ou dxvk (outros) */
    CHECK(re5_port_get("graphics", "RE5_GFX") != NULL);
    CHECK(re5_sys_ext_set(RE5_SYS_OPT_FSR, 2) == 1);          /* balanced (ao vivo no vk2) */
    CHECK(!strcmp(re5_port_get("fsr", "preset"), "balanced"));
    CHECK(re5_sys_ext_set(RE5_SYS_OPT_LATENCY, 1) == 1);      /* 1 quadro em voo (ao vivo no vk2) */
    CHECK(!strcmp(re5_port_get("graphics", "RE5VK2_LATENCY"), "1"));
    CHECK(re5_sys_ext_set(RE5_SYS_OPT_CPU_THREADS, 5) == 1);  /* 6 threads */
    CHECK(!strcmp(re5_port_get("port_cpu", "job_threads"), "6"));

    /* Recarrega do disco e confirma persistência */
    re5_port_reset();
    CHECK(re5_port_load(path) == 0);
    re5_menu_ext_reset();
    re5_sys_ext_reset();
    CHECK_EQ_U32(re5_menu_ext_get(RE5_AI_OPT_HERB_MIX), 0);
    CHECK_EQ_U32(re5_sys_ext_get(RE5_SYS_OPT_RENDERER), 1);
    CHECK_EQ_U32(re5_sys_ext_get(RE5_SYS_OPT_FSR), 2);
    CHECK_EQ_U32(re5_sys_ext_get(RE5_SYS_OPT_LATENCY), 1);
    CHECK_EQ_U32(re5_sys_ext_get(RE5_SYS_OPT_CPU_THREADS), 5);

    /* Ação de limpar cache */
    CHECK_EQ_U32(re5_sys_ext_arrows(RE5_SYS_OPT_CACHE_CLEAR), 2);
    CHECK(re5_sys_ext_adjust(RE5_SYS_OPT_CACHE_CLEAR, +1) == 1);
    CHECK_EQ_U32(re5_sys_ext_get(RE5_SYS_OPT_CACHE_CLEAR), 1);

    /* ---- 3. Painel Multiplayer LAN + Edição Inline (Nome e IP) ---- */
    CHECK(re5_net_ext_count() == RE5_NET_OPT_COUNT);
    CHECK(re5_net_ext_is_editing() == 0);

    /* Sem edição aberta, eventos SDL não são consumidos */
    SDL_Event dummy;
    memset(&dummy, 0, sizeof dummy);
    dummy.type = SDL_KEYDOWN;
    dummy.key.keysym.scancode = SDL_SCANCODE_A;
    CHECK(re5_menu_ext_sdl_event(&dummy) == 0);

    /* Edição inline de Nome do Jogador (seta direita ou ativação abre edição; Enter salva o texto) */
    CHECK_EQ_U32(re5_net_ext_arrows(RE5_NET_OPT_NAME), 2u);
    CHECK_EQ_U32(re5_net_ext_arrows(RE5_NET_OPT_HOSTS), 2u);
    CHECK(re5_net_ext_adjust(RE5_NET_OPT_NAME, +1) == 1);
    CHECK(re5_net_ext_is_editing() == 1);
    CHECK_EQ_U32(re5_net_ext_arrows(RE5_NET_OPT_NAME), 0u);
    send_key(SDL_SCANCODE_DELETE);
    send_text("Sheva");
    send_text("X");
    send_key(SDL_SCANCODE_BACKSPACE);
    send_key(SDL_SCANCODE_RETURN);
    CHECK(re5_net_ext_is_editing() == 0);
    char val[64];
    re5_net_ext_value(RE5_NET_OPT_NAME, val, sizeof val);
    CHECK(!strcmp(val, "Sheva"));

    /* Edição inline de IP do Host: rejeita IP inválido, aceita IP válido e cancela com ESC */
    CHECK(re5_net_ext_activate(RE5_NET_OPT_HOSTS) == 1);
    send_key(SDL_SCANCODE_DELETE);
    send_text("999.999.999.999");
    send_key(SDL_SCANCODE_RETURN);
    CHECK(re5_net_ext_is_editing() == 1); /* permanece editando com mensagem de erro */
    send_key(SDL_SCANCODE_DELETE);
    send_text("192.168.0.42");
    send_key(SDL_SCANCODE_RETURN);
    CHECK(re5_net_ext_is_editing() == 0);
    re5_net_ext_value(RE5_NET_OPT_HOSTS, val, sizeof val);
    CHECK(!strcmp(val, "192.168.0.42"));

    /* Cancelar edição com ESC mantém o IP anterior */
    CHECK(re5_net_ext_activate(RE5_NET_OPT_HOSTS) == 1);
    send_key(SDL_SCANCODE_DELETE);
    send_text("10.0.0.1");
    send_key(SDL_SCANCODE_ESCAPE);
    CHECK(re5_net_ext_is_editing() == 0);
    re5_net_ext_value(RE5_NET_OPT_HOSTS, val, sizeof val);
    CHECK(!strcmp(val, "192.168.0.42"));

    /* Toggle de Multiplayer LAN e Aceitar Entrada */
    CHECK(re5_net_ext_adjust(RE5_NET_OPT_ENABLED, -1) == 1);
    CHECK(!strcmp(re5_port_get("net", "RE5_LAN_OFF"), "1"));
    CHECK(re5_net_ext_adjust(RE5_NET_OPT_AUTO_ACCEPT, +1) == 1);
    CHECK(steam_lan_get_auto_accept() == 1);

    /* [ai] e [port_cpu] não viram variáveis de ambiente */
    re5_port_apply_env();
    CHECK(getenv("partner_herb_mix") == NULL);
    CHECK(getenv("job_threads") == NULL);

    remove(path);
    remove(lan_path);
    CHECK_DONE();
}
