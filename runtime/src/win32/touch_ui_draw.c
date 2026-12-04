/*
 * touch_ui_draw.c - desenho dos controles de toque no Present (ver re5/touch_ui.h).
 *
 * Como o menu LAN (lan_menu.c): triângulos coloridos com alfa no back buffer, antes do
 * Present, pelo IDirect3DDevice9; serve a qualquer renderizador atrás da ponte D3D9.
 * Diferença: o bloco de estado é criado uma vez e só recapturado a cada quadro, e o
 * vetor de vértices é estático (zero alocação por quadro).
 *
 * Limite conhecido: o back buffer do jogo é o da resolução de renderização (360p no A54)
 * e o upscale para a tela acontece depois do Present, dentro do renderizador. Os botões
 * saem com borda macia (1 px de alfa decrescente), mas não tão nítidos quanto o
 * desenho na resolução da tela. Nitidez total exigiria desenhar depois do upscale, em
 * cada renderizador.
 */
#include <stdio.h>

#include <SDL2/SDL.h>

#if defined(RE5_HOST_WINDOWS)
#include <windows.h>
#endif
#include <d3d9.h>

#include "re5/d3d9_bridge.h"
#include "re5/log.h"
#include "re5/touch.h"
#include "re5/touch_ui.h"
#include "re5/user32.h"

#define MAX_VTX 16384u   /* ~7,6 mil no pior caso medido (tests/unit/test_touch_ui.c); estourar corta botões em silêncio */

static re5_lan_vtx g_vtx[MAX_VTX];
static IDirect3DStateBlock9 *g_sb;
static IDirect3DDevice9 *g_sb_dev;

void re5_touch_ui_device_release(IDirect3DDevice9 *dev)
{
    (void)dev;
    if (g_sb) g_sb->lpVtbl->Release(g_sb);
    g_sb = NULL;
    g_sb_dev = NULL;
}

void re5_touch_ui_draw(IDirect3DDevice9 *dev)
{
    if (!dev || !re5_touch_ui_enabled()) return;
    uint32_t ms = SDL_GetTicks();
    re5_tui_set_source((int)re5_input_active());
    re5_tui_set_gameplay(re5_user32_is_cursor_hidden() ? 1 : 0, ms);
    re5_tui_tick(ms);

    /* O device do vk2 deixa CreateStateBlock / SetFVF / DrawPrimitiveUP como "sem implementação" (aborta o
     * jogo, D8), como o lan_menu.c já trata. Sob RE5_GFX=vk2 a lógica do toque continua (acima), mas o
     * desenho nativo não existe: no Android o app usa os controles em View (TouchControlsView) quando o
     * renderizador é o vk2 (GameActivity). Desenhar o toque pelo vk2 é pendência (docs/INTEGRACAO_CONTROLES.md). */
    if (re5_gfx_mode() == RE5_GFX_VK2) {
        static int warned;
        if (!warned) {
            warned = 1;
            RE5_WARN("touch_ui", "renderizador vk2: o toque nativo não desenha (use os controles em View)");
        }
        return;
    }

    IDirect3DSurface9 *bb = NULL, *rt0 = NULL, *ds = NULL;
    if (FAILED(dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    D3DSURFACE_DESC desc;
    bb->lpVtbl->GetDesc(bb, &desc);
    re5_tui_set_aspect((float)desc.Width / (float)desc.Height);
    uint32_t nv = re5_tui_build((float)desc.Width, (float)desc.Height, g_vtx, MAX_VTX);
    if (nv >= 3) {
        if (g_sb_dev != dev) {   /* o bloco de estado vale para um device só */
            if (g_sb) g_sb->lpVtbl->Release(g_sb);
            g_sb = NULL;
            g_sb_dev = dev;
            dev->lpVtbl->CreateStateBlock(dev, D3DSBT_ALL, &g_sb);
        }
        if (g_sb && SUCCEEDED(g_sb->lpVtbl->Capture(g_sb))) {
            dev->lpVtbl->GetRenderTarget(dev, 0, &rt0);
            dev->lpVtbl->GetDepthStencilSurface(dev, &ds);
            D3DVIEWPORT9 vp = {0, 0, desc.Width, desc.Height, 0.0f, 1.0f};
            dev->lpVtbl->SetRenderTarget(dev, 0, bb);
            dev->lpVtbl->SetDepthStencilSurface(dev, NULL);
            dev->lpVtbl->SetViewport(dev, &vp);
            dev->lpVtbl->SetVertexShader(dev, NULL);
            dev->lpVtbl->SetPixelShader(dev, NULL);
            dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
            dev->lpVtbl->SetTexture(dev, 0, NULL);
            dev->lpVtbl->SetTexture(dev, 1, NULL);
            dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, FALSE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_ZWRITEENABLE, FALSE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHABLENDENABLE, TRUE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            dev->lpVtbl->SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_FOGENABLE, FALSE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_SCISSORTESTENABLE, FALSE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILENABLE, FALSE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHATESTENABLE, FALSE);
            dev->lpVtbl->SetRenderState(dev, D3DRS_COLORWRITEENABLE, 0xF);
            dev->lpVtbl->SetRenderState(dev, D3DRS_SRGBWRITEENABLE, FALSE);
            dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            dev->lpVtbl->SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, nv / 3, g_vtx, sizeof g_vtx[0]);
            g_sb->lpVtbl->Apply(g_sb);
            dev->lpVtbl->SetRenderTarget(dev, 0, rt0);
            dev->lpVtbl->SetDepthStencilSurface(dev, ds);
            if (rt0) rt0->lpVtbl->Release(rt0);
            if (ds) ds->lpVtbl->Release(ds);
        }
    }
    bb->lpVtbl->Release(bb);
}
