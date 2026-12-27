/*
 * test_vk2_passes_gpu.c - imagem certa com e sem a economia de passes do vk2, numa GPU de verdade e sem o jogo.
 *
 * Repete por alguns quadros uma sequência que junta os casos: Clear e troca de alvo sem draw, alvo só limpo lido por
 * amostra, por cópia e por leitura da CPU, textura recém-desenhada amostrada com o passe da cena aberto, profundidade
 * limpa com um alvo e usada com outro, alvo maior que a área do passe e nível de mip. Confere pixels e contadores.
 * O ctest roda com as chaves ligadas e com RE5VK2_EAGER_BARRIER=0 RE5VK2_CLEAR_PARK=0. Sai com 77 sem vídeo ou GPU.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>

#include "check.h"
#include "re5/runtime.h"
#include "re5/d3d9_bridge.h"
#include "vk2_core.h"

const re5_func_entry re5_lifted_table[1];
const uint32_t re5_lifted_count = 0;

#define SKIP 77
#define GUEST_HWND 0x00010010u
#define N 64
#define FRAMES 6

static re5_thread *T;
static HWND g_hwnd;
static void *test_window(uint32_t hwnd) { return hwnd == GUEST_HWND ? g_hwnd : NULL; }

static uint32_t vcall(uint32_t obj, uint32_t slot, int n, const uint32_t *args)
{
    uint32_t a[16];
    a[0] = obj;
    for (int i = 0; i < n; i++) a[i + 1] = args[i];
    return re5_guest_call(T, rd32(rd32(obj) + 4 * slot), n + 1, a);
}

/* vs_3_0: posição e coordenada passam direto. ps_3_0: constante c0, ou a textura s0 (texld_pp: FP16 com RE5VK2_FP16). */
#define P0 0x90E40000u
static const DWORD k_vs[] = {0xFFFE0300u, 0x0200001Fu, 0x80000000u, 0x900F0000u, 0x0200001Fu, 0x80000005u, 0x900F0001u,
                             0x0200001Fu, 0x80000000u, 0xE00F0000u, 0x0200001Fu, 0x80000005u, 0xE00F0001u,
                             0x02000001u, 0xE00F0000u, P0, 0x02000001u, 0xE00F0001u, P0 + 1u, 0x0000FFFFu};
static const DWORD k_ps_c[] = {0xFFFF0300u, 0x02000001u, 0x800F0800u, 0xA0E40000u, 0x0000FFFFu};
static const DWORD k_ps_t[] = {0xFFFF0300u, 0x0200001Fu, 0x80000005u, 0x90030000u, 0x0200001Fu, 0x90000000u, 0xA00F0800u,
                               0x03000042u, 0x802F0000u, P0, 0xA0E40800u, 0x02000001u, 0x800F0800u, 0x80E40000u, 0x0000FFFFu};

static IDirect3DDevice9 *D;
#define DV D->lpVtbl
static vk_device *V;
static IDirect3DVertexBuffer9 *g_vb;
static IDirect3DVertexShader9 *g_vs;
static IDirect3DPixelShader9 *g_pc, *g_pt;
static UINT g_used;
#define OK(x) CHECK_EQ_U32((uint32_t)(x), D3D_OK)

/* retângulo em pixels num alvo de lado n, na profundidade z; tex NULL = cor fixa */
static void quad(int n, int x0, int y0, int x1, int y1, float z, D3DCOLOR c, IDirect3DTexture9 *tex)
{
    float v[4][6];
    for (int i = 0; i < 4; i++) {
        const float x = (float)(i & 1 ? x1 : x0), y = (float)(i & 2 ? y1 : y0);
        const float q[6] = {2.0f * x / (float)n - 1.0f, 1.0f - 2.0f * y / (float)n, z, 1.0f, 0.5f, 0.5f};
        memcpy(v[i], q, sizeof q);
    }
    void *p;
    OK(g_vb->lpVtbl->Lock(g_vb, g_used * sizeof v[0], sizeof v, &p, D3DLOCK_NOOVERWRITE));
    memcpy(p, v, sizeof v);
    g_vb->lpVtbl->Unlock(g_vb);
    const float f[4] = {(float)(c >> 16 & 255) / 255.f, (float)(c >> 8 & 255) / 255.f, (float)(c & 255) / 255.f, (float)(c >> 24) / 255.f};
    OK(DV->SetPixelShaderConstantF(D, 0, f, 1));
    OK(DV->SetPixelShader(D, tex ? g_pt : g_pc));
    OK(DV->SetTexture(D, 0, (IDirect3DBaseTexture9 *)tex));
    OK(DV->DrawPrimitive(D, D3DPT_TRIANGLESTRIP, g_used, 2));
    g_used += 4;
}

typedef struct { IDirect3DTexture9 *t; IDirect3DSurface9 *s; } target;
static target mk(UINT n, UINT levels, UINT level)
{
    target r;
    OK(DV->CreateTexture(D, n, n, levels, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &r.t, NULL));
    OK(r.t->lpVtbl->GetSurfaceLevel(r.t, level, &r.s));
    return r;
}

static void expect(const char *what, int frame, IDirect3DSurface9 *s, UINT n, UINT x, UINT y, D3DCOLOR want)
{
    IDirect3DSurface9 *m;
    D3DLOCKED_RECT l;
    OK(DV->CreateOffscreenPlainSurface(D, n, n, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &m, NULL));
    OK(DV->GetRenderTargetData(D, s, m));
    OK(m->lpVtbl->LockRect(m, &l, NULL, D3DLOCK_READONLY));
    const D3DCOLOR got = *(const D3DCOLOR *)((const uint8_t *)l.pBits + y * (UINT)l.Pitch + x * 4u);
    m->lpVtbl->UnlockRect(m);
    m->lpVtbl->Release(m);
    if (got != want) printf("quadro %d, %s (%u,%u): %08X, esperado %08X\n", frame, what, x, y, (unsigned)got, (unsigned)want);
    CHECK(got == want);
}

static void clear(DWORD f, D3DCOLOR c, float z) { OK(DV->Clear(D, 0, NULL, f, c, z, 0)); }
static void rt(IDirect3DSurface9 *s, IDirect3DSurface9 *ds)
{
    OK(DV->SetRenderTarget(D, 0, s));
    OK(DV->SetDepthStencilSurface(D, ds));
}

int main(void)
{
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { printf("pulado: SDL sem vídeo\n"); return SKIP; }
    SDL_Window *w = SDL_CreateWindow("test_vk2_passes_gpu", 0, 0, 128, 128, SDL_WINDOW_HIDDEN);
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!w || !SDL_GetWindowWMInfo(w, &info)) { printf("pulado: sem janela\n"); return SKIP; }
    g_hwnd = info.info.win.window;
    CHECK(re5_runtime_init() == 0);
    CHECK(re5_process_init(0x00400000u) == 0);
    T = re5_thread_attach(1u << 20);
    uint32_t mem = re5_mem_alloc(0x10000u, RE5_PAGE_READWRITE, "teste");
    re5_d3d9_backend b = *re5_d3d9_host_backend();
    b.window = test_window;
    re5_d3d9_set_backend(&b);
    const uint32_t sdk = D3D_SDK_VERSION;
    uint32_t d3d = re5_guest_call(T, re5_import_bind("d3d9.dll", "Direct3DCreate9", 0), 1, &sdk);
    if (!d3d || !vcall(d3d, 4, 0, NULL)) { printf("pulado: sem adaptador\n"); return SKIP; }
    const uint32_t v[14] = {128, 128, D3DFMT_X8R8G8B8, 1, 0, 0, D3DSWAPEFFECT_DISCARD, GUEST_HWND,
                            1, 1, D3DFMT_D24S8, 0, 0, D3DPRESENT_INTERVAL_IMMEDIATE};
    memset(re5_g2h(mem), 0, 256);
    for (int i = 0; i < 14; i++) wr32(mem + 4u * (uint32_t)i, v[i]);
    const uint32_t cd[6] = {0, D3DDEVTYPE_HAL, GUEST_HWND, D3DCREATE_HARDWARE_VERTEXPROCESSING, mem, mem + 128};
    uint32_t hr = vcall(d3d, 16, 6, cd);
    if (hr != D3D_OK) { printf("pulado: CreateDevice -> 0x%08X\n", hr); return SKIP; }
    D = re5_d3d9_host_object(rd32(mem + 128));
    V = (vk_device *)D;

    static const D3DVERTEXELEMENT9 el[] = {{0, 0, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_POSITION, 0},
                                           {0, 16, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, D3DDECL_END()};
    IDirect3DVertexDeclaration9 *decl;
    OK(DV->CreateVertexDeclaration(D, el, &decl));
    OK(DV->SetVertexDeclaration(D, decl));
    OK(DV->CreateVertexShader(D, k_vs, &g_vs));
    OK(DV->CreatePixelShader(D, k_ps_c, &g_pc));
    OK(DV->CreatePixelShader(D, k_ps_t, &g_pt));
    OK(DV->SetVertexShader(D, g_vs));
    OK(DV->CreateVertexBuffer(D, 1u << 16, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &g_vb, NULL));
    OK(DV->SetStreamSource(D, 0, g_vb, 0, 24));
    OK(DV->SetRenderState(D, D3DRS_CULLMODE, D3DCULL_NONE));

    target S = mk(N, 1, 0), A = mk(N, 1, 0), B = mk(N, 1, 0), C = mk(N, 1, 0), E = mk(N, 1, 0), G = mk(2 * N, 1, 0), M = mk(N, 3, 1);
    IDirect3DSurface9 *z, *zg, *bb, *m0;
    OK(DV->CreateDepthStencilSurface(D, N, N, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &z, NULL));
    OK(DV->CreateDepthStencilSurface(D, 2 * N, 2 * N, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &zg, NULL));
    OK(DV->GetRenderTarget(D, 0, &bb));
    OK(M.t->lpVtbl->GetSurfaceLevel(M.t, 0, &m0));
    const DWORD CZ = D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER;

    uint32_t last = 0, eager0 = 0, load0 = 0, late0 = 0;
    for (int f = 0; f < FRAMES; f++) {
        const D3DCOLOR k = 0xFF000000u | (D3DCOLOR)(f + 1) * 0x101u;   /* muda a cada quadro: pega conteúdo velho */
        const uint32_t p0 = V->tm.passes;
        if (f == FRAMES - 1) eager0 = V->tm.eager, load0 = V->tm.park_load, late0 = V->late.n;
        OK(DV->BeginScene(D));
        /* A só limpo; a cena abre sem lê-lo e o lê no meio */
        rt(A.s, NULL);
        clear(D3DCLEAR_TARGET, 0xFF800000u, 1);   /* morto: o próximo cobre */
        rt(C.s, NULL);
        rt(A.s, NULL);
        clear(D3DCLEAR_TARGET, k | 0x400000u, 1);
        rt(S.s, z);
        clear(CZ, 0xFF0000FFu, 1.0f);
        quad(N, 0, 0, N / 2, N, 0.5f, 0xFF00FF00u, NULL);
        quad(N, N / 2, 0, N, N / 2, 0.5f, 0, A.t);
        /* B desenhado; a cena reabre, desenha sem ler B e depois lê */
        rt(B.s, NULL);
        quad(N, 0, 0, N, N, 0.0f, k | 0x200000u, NULL);
        rt(S.s, z);
        quad(N, 0, 0, N / 2, N, 0.7f, 0xFFFFFFFFu, NULL);           /* atrás: a profundidade sobreviveu à reabertura? */
        quad(N, N / 2, N / 2, N, N, 0.5f, 0, B.t);
        /* profundidade limpa com A preso, usada com a cena: a cor da cena fica */
        rt(A.s, z);
        clear(D3DCLEAR_ZBUFFER, 0, 0.3f);
        rt(S.s, z);
        quad(N, 0, 0, N, N, 0.5f, 0xFFFFFFFFu, NULL);               /* atrás de 0,3: nada muda */
        quad(N, 0, 0, 8, 8, 0.2f, 0xFFFF00FFu, NULL);
        /* cópia de um alvo só limpo */
        rt(C.s, NULL);
        clear(D3DCLEAR_TARGET, k | 0x600000u, 1);
        rt(S.s, z);
        OK(DV->StretchRect(D, C.s, NULL, E.s, NULL, D3DTEXF_NONE));
        rt(C.s, NULL);
        clear(D3DCLEAR_TARGET, k | 0x700000u, 1);                    /* não pode chegar em E */
        /* profundidade 128 limpa e usada primeiro num passe de 64: o resto dela também tem de estar limpo */
        rt(G.s, zg);
        clear(CZ, 0xFF101010u, 0.4f);
        rt(B.s, zg);
        quad(N, 0, 0, 8, 8, 0.2f, 0xFFFF00FFu, NULL);
        rt(G.s, zg);
        quad(2 * N, N, N, 2 * N, 2 * N, 0.5f, 0xFFFFFFFFu, NULL);   /* atrás */
        quad(2 * N, 0, N, N, 2 * N, 0.3f, k | 0x300000u, NULL);     /* na frente */
        /* nível 1 limpo não toca o nível 0 */
        rt(m0, NULL);
        clear(D3DCLEAR_TARGET, k | 0x110000u, 1);
        rt(M.s, NULL);
        clear(D3DCLEAR_TARGET, k | 0x220000u, 1);
        rt(bb, NULL);
        clear(D3DCLEAR_TARGET, k, 1);
        OK(DV->EndScene(D));
        last = V->tm.passes - p0;
        if (f == FRAMES - 1) eager0 = V->tm.eager - eager0, load0 = V->tm.park_load - load0;

        expect("cena esquerda", f, S.s, N, 16, 40, 0xFF00FF00u);
        expect("cena canto", f, S.s, N, 3, 3, 0xFFFF00FFu);
        expect("amostra de A", f, S.s, N, 48, 16, k | 0x400000u);
        expect("amostra de B", f, S.s, N, 48, 48, k | 0x200000u);
        expect("A", f, A.s, N, 5, 5, k | 0x400000u);
        expect("B", f, B.s, N, 3, 3, 0xFFFF00FFu);
        expect("cópia", f, E.s, N, 60, 60, k | 0x600000u);
        expect("C", f, C.s, N, 60, 60, k | 0x700000u);
        expect("G limpo", f, G.s, 2 * N, 10, 10, 0xFF101010u);
        expect("G atrás", f, G.s, 2 * N, 100, 100, 0xFF101010u);
        expect("G frente", f, G.s, 2 * N, 10, 100, k | 0x300000u);
        expect("nível 0", f, m0, N, 63, 63, k | 0x110000u);
        expect("nível 1", f, M.s, N / 2, 31, 31, k | 0x220000u);
        rt(bb, NULL);
        clear(D3DCLEAR_TARGET, k, 1);
        HRESULT pr = DV->Present(D, NULL, NULL, NULL, NULL);
        CHECK(pr == D3D_OK || pr == (HRESULT)0x08760878);
    }
    const char *e = getenv("RE5VK2_CLEAR_PARK"), *g = getenv("RE5VK2_EAGER_BARRIER");
    const int park = !(e && *e == '0'), eager = !(g && *g == '0');
    printf("passes no último quadro: %u; barreiras adiantadas %u, Clears dobrados %u\n", last, eager0, load0);
    CHECK(eager ? eager0 >= 2 && V->late.n == late0 : eager0 == 0);   /* em regime, nenhum par novo = nenhuma divisão */
    CHECK(park ? load0 == 2 : load0 == 0);
    CHECK_EQ_U32(V->park.n, 0);
    CHECK_EQ_U32(last, park ? (eager ? 6 : 8) : eager ? 14 : 16);
    CHECK_DONE();
}
