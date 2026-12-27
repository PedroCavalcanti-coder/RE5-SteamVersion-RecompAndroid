/*
 * fg_present.c - o Present do vk2 com a geração de quadros, sem o jogo: cria o device numa janela pequena, pinta retângulos em
 * movimento e mede os quadros reais por segundo. Uso (Windows): fg_present [segundos] [ms de CPU por quadro]
 * As chaves são as do vk2: RE5VK2_FRAMEGEN, RE5VK2_FRAMEGEN_DLL, RE5VK2_FSR, RE5VK2_PRESENT... Troca de tamanho (Reset) no meio.
 */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <d3d9.h>

#include "re5/runtime.h"
#include "re5/stats.h"
#include "re5/vk2.h"

const re5_func_entry re5_lifted_table[1] = {{0u, 0}};   /* sem código do jogo */
const uint32_t re5_lifted_count = 0;

int main(int ac, char **av)
{
    const double secs = ac > 1 ? atof(av[1]) : 12;
    const DWORD work = ac > 2 ? (DWORD)atoi(av[2]) : 20;
    WNDCLASSA wc = {.lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "fgtest"};
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "fgtest", "teste do vk2", WS_POPUP, 40, 40, 640, 360, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    timeBeginPeriod(1);
    static struct { void *v[64]; } dummy;
    IDirect3D9 *d3d = vk2_wrap_d3d9(&dummy);
    D3DPRESENT_PARAMETERS pp = {.BackBufferWidth = 640, .BackBufferHeight = 360, .BackBufferFormat = D3DFMT_X8R8G8B8, .BackBufferCount = 1,
                                .SwapEffect = D3DSWAPEFFECT_DISCARD, .hDeviceWindow = w, .Windowed = TRUE,
                                .PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE};
    IDirect3DDevice9 *d = NULL;
    if (d3d->lpVtbl->CreateDevice(d3d, 0, D3DDEVTYPE_HAL, w, 0x40, &pp, &d) != D3D_OK) { puts("CreateDevice falhou"); return 1; }
    const uint64_t t0 = re5_stat_now_ns();
    uint64_t t1 = t0;
    uint32_t n = 0;
    int reset = 0;
    while ((double)(t1 = re5_stat_now_ns()) - (double)t0 < secs * 1e9) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
        if (!reset && (double)(t1 - t0) > secs * 0.8e9) {   /* outra resolução: a cadeia é refeita */
            reset = 1;
            pp.BackBufferWidth = 480;
            pp.BackBufferHeight = 270;
            if (d->lpVtbl->Reset(d, &pp) != D3D_OK) { puts("Reset falhou"); return 1; }
        }
        d->lpVtbl->BeginScene(d);
        d->lpVtbl->Clear(d, 0, NULL, D3DCLEAR_TARGET, 0xFF405060, 1, 0);
        for (LONG i = 0; i < 6; i++) {
            const LONG x = (LONG)((n * 4 + (uint32_t)i * 71) % 400), y = 20 + i * 40;
            const D3DRECT r = {x, y, x + 40, y + 24};
            d->lpVtbl->Clear(d, 1, &r, D3DCLEAR_TARGET, 0xFF000000u | (0x3355FFu * (uint32_t)(i + 1)), 1, 0);
        }
        d->lpVtbl->EndScene(d);
        if (work) Sleep(work);
        if (d->lpVtbl->Present(d, NULL, NULL, NULL, NULL) != D3D_OK) { puts("Present falhou"); return 1; }
        n++;
    }
    printf("RESULTADO: %.1f quadros reais/s (%u em %.1f s)\n", n / ((double)(t1 - t0) / 1e9), n, (double)(t1 - t0) / 1e9);
    fflush(stdout);
    d->lpVtbl->Release(d);
    DestroyWindow(w);
    return 0;
}
