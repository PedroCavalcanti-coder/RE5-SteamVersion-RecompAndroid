/*
 * d3d9_bridge.h - ponte COM do Direct3D 9 (etapa 4.2, decisão D4).
 *
 * O guest recebe, para cada objeto do Direct3D do host (IDirect3D9,
 * IDirect3DDevice9, texturas, buffers...), um objeto-sombra de 16 bytes na
 * memória do guest:
 *   +0  vtable (uma por interface, de thunks stdcall: COM conta o this)
 *   +4  handle (re5_handle_new, tipo RE5_H_COM) -> objeto do host
 *   +8  tipo (d9_kind)
 *   +12 'D3D9'
 * Ponteiros do host nunca entram na memória do guest. A tabela de métodos vem
 * do d3d9.h (scripts/gen_d3d9_bridge.py); método sem handler aborta com
 * "Interface::Método sem implementação" (D8).
 *
 * O backend é o Direct3D 9 do host: no Windows o d3d9.dll x64 (o do sistema ou
 * o do DXVK, via RE5_D3D9_DLL); no Linux/Android a DXVK native
 * (libdxvk_d3d9.so, via RE5_D3D9_LIB). Os testes trocam o backend por um falso.
 */
#ifndef RE5_D3D9_BRIDGE_H
#define RE5_D3D9_BRIDGE_H

#include <stdint.h>

/* Família do backend: DXVK (padrão), um tradutor D3D9->GL externo ou o Vulkan 1.1 nativo (vk2). */
typedef enum {
    RE5_GFX_DXVK = 0,
    RE5_GFX_GL   = 1,
    RE5_GFX_VK2  = 2
} re5_gfx_backend;

/* Interpreta RE5_GFX ("", "dxvk", "gl", "vk2"). 0 = valido, -1 = desconhecido (inclusive os removidos
 * vkmali, vkadreno e re5vk). */
int re5_parse_gfx_mode(const char *env, re5_gfx_backend *out);
re5_gfx_backend re5_gfx_mode(void);

/* Windows: declara o processo ciente do DPI por monitor (o que o original ganha pela marca
 * HIGHDPIAWARE de compatibilidade). Sem isso, com escala de tela != 100%, o Windows desenha a
 * janela numa resolução lógica e estica a imagem: borrada e com uma passada extra no compositor.
 * Chamar antes de criar qualquer janela. Devolve 1 se o processo ficou ciente do DPI, 0 se não;
 * fora do Windows não faz nada e devolve 1. */
int re5_host_dpi_aware(void);

typedef struct {
    const char *name;
    /* Direct3DCreate9 do host: devolve um IDirect3D9* do host, ou NULL. */
    void *(*create9)(uint32_t sdk_version);
    /* HWND do guest -> janela que o Direct3D do host aceita (HWND nativo no
     * Windows, SDL_Window* na DXVK native). NULL se a janela não existe no host. */
    void *(*window)(uint32_t guest_hwnd);
} re5_d3d9_backend;

/* Backend do host (runtime/src/gfx/d3d9_host.c). */
const re5_d3d9_backend *re5_d3d9_host_backend(void);

/* Renderizador que de fato carregou neste processo ("Vulkan 1.1", "DXVK 3.1.1", "DirectX 9.0c"...), o que o
 * benchmark do jogo mostra (d3d9_host.c troca o texto "DirectX 9.0c" do RE5 por ele no Direct3DCreate9). */
const char *re5_d3d9_render_name(void);

/* Android: ANativeWindow_setFrameRate(janela, RE5_FRAME_RATE, FIXED_SOURCE) uma vez por janela
 * (padrão 60; 0 desliga). Painéis de taxa variável (LTPO) não derrubam a cadência quando um quadro
 * atrasa. Sem efeito fora do Android ou abaixo da API 30. */
void re5_android_frame_rate(void *anw);

/* Android, janela em segundo plano (d3d9_host.c): ANativeWindow atual do jogo (NULL sem superfície),
 * geração da superfície (muda a cada volta do segundo plano) e o portão do Present. */
void *re5_android_current_window(void);
uint32_t re5_android_surface_gen(void);
void re5_android_present_enter(void);
void re5_android_present_leave(void);
/* dsound.c: pausa (1) / retoma (0) a saída de áudio do host junto com o portão. */
void re5_dsound_pause(int on);
/* kernel32.c: congela (1) / solta (0) o relógio que o jogo vê (QPC, GetTickCount, timeGetTime). */
void re5_k32_clock_pause(int on);

/* Troca o backend (testes). NULL volta ao do host. */
void re5_d3d9_set_backend(const re5_d3d9_backend *b);

/* D3DPRESENT_PARAMETERS do guest (56 bytes, HWND de 32 bits) <-> do host
 * (`host` aponta um D3DPRESENT_PARAMETERS do host). from_guest traduz
 * hDeviceWindow pelo backend; -1 se a janela não existe no host. to_guest
 * devolve o que o Direct3D preencheu (BackBufferCount 0 -> 1...), menos o
 * hDeviceWindow, que continua o do guest. */
int  re5_d3d9_pp_from_guest(uint32_t va, void *host);
void re5_d3d9_pp_to_guest(const void *host, uint32_t va);

/* Objeto do host atrás de um objeto do guest (NULL se não for da ponte). */
void *re5_d3d9_host_object(uint32_t guest_obj);

/* Diagnóstico: Present já feitos e objetos do guest vivos. */
uint32_t re5_d3d9_present_count(void);
/* Limite de FPS (RE5_FPS_CAP=<fps>; o launcher do Android o oferece): o próximo prazo de quadro a
 * partir de `now`, do prazo anterior e do período. Atrasado mais de um período = recomeça de now
 * (sem rajada de quadros para "recuperar"). */
uint64_t re5_frame_cap_next(uint64_t now_ns, uint64_t prev_deadline_ns, uint64_t period_ns);
/* Período em ns de um limite em fps (1..1000); fora disso 0 = sem limite. */
int64_t re5_fps_cap_period_ns(long fps);
/* Troca o limite com o jogo rodando (menu do jogo, re5_port.ini); vale no quadro seguinte e vence o
 * RE5_FPS_CAP da partida. fps <= 0 = sem limite. */
void re5_fps_cap_set(long fps);
uint32_t re5_d3d9_live_objects(void);

/* Android: a taxa que o jogo leu ou gravou em DISPLAY.RefreshRate (kernel32_file.c). 0 = não mexe. */
void re5_android_game_refresh(int hz);

#endif /* RE5_D3D9_BRIDGE_H */
