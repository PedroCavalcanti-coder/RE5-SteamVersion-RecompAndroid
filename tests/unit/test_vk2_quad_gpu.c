/*
 * test_vk2_quad_gpu.c - numa GPU de verdade e sem o jogo: (1) os quads do vk2_quad.h dão a mesma imagem pelo passe, com o
 * shader original, e por compute; (2) um passe aberto sem a profundidade (RE5VK2_DS_DROP) não muda a imagem nem o conteúdo dela.
 *
 * O bytecode do jogo não está no repositório: a parte 1 lê o manifesto de shaders gravado num aparelho (vk2.shaders), pelo
 * caminho em RE5VK2_TEST_SHADERS. Sem ele só roda a parte 2. Sai com 77 sem vídeo ou GPU.
 */
#include <math.h>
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

static IDirect3DDevice9 *D;
#define DV D->lpVtbl
static vk_device *V;
#define OK(x) CHECK_EQ_U32((uint32_t)(x), D3D_OK)
static IDirect3DVertexBuffer9 *g_vb;
static UINT g_used;

/* ---- manifesto: registros [tipo][tamanho][carga]; shader = {0 VS / 1 PS, hash, dwords, bytecode} ---- */
static uint8_t *g_man;
static size_t g_man_n;
static const DWORD *shader(int pixel, uint32_t hash)
{
    for (size_t o = 40; o + 8 <= g_man_n;) {
        uint32_t h[5];
        memcpy(h, g_man + o, 8);
        o += 8;
        if (o + h[1] > g_man_n) break;
        if (h[0] == 1 && h[1] >= 12) {
            memcpy(h + 2, g_man + o, 12);
            if (h[2] == (uint32_t)pixel && h[3] == hash) return (const DWORD *)(const void *)(g_man + o + 12);
        }
        o += h[1];
    }
    return NULL;
}

/* Quad de tela cheia; conv 0 = meio pixel do D3D9 na posição, 1 = na coordenada. */
static void quad(UINT w, UINT h, int conv, float x1)
{
    float v[4][6];
    for (int i = 0; i < 4; i++) {
        const float ox = conv ? 0 : 1.0f / (float)w, oy = conv ? 0 : 1.0f / (float)h;
        const float u = (float)(i & 1), t = (float)(i >> 1);
        const float q[6] = {(i & 1 ? x1 : -1.0f) - ox, (i & 2 ? -1.0f : 1.0f) + oy, 0.5f, 0, u + (conv ? 0.5f / (float)w : 0), t + (conv ? 0.5f / (float)h : 0)};
        memcpy(v[i], q, sizeof q);
    }
    void *p;
    if (g_used + 4 > 2000) g_used = 0;
    OK(g_vb->lpVtbl->Lock(g_vb, g_used * 24, sizeof v, &p, g_used ? D3DLOCK_NOOVERWRITE : D3DLOCK_DISCARD));
    memcpy(p, v, sizeof v);
    g_vb->lpVtbl->Unlock(g_vb);
    OK(DV->DrawPrimitive(D, D3DPT_TRIANGLESTRIP, g_used, 2));
    g_used += 4;
}

static uint32_t rnd(void)
{
    static uint32_t s = 0x12345678u;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}

static void read_back(IDirect3DSurface9 *s, UINT w, UINT h, uint32_t *out)
{
    IDirect3DSurface9 *m;
    D3DLOCKED_RECT l;
    OK(DV->CreateOffscreenPlainSurface(D, w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &m, NULL));
    OK(DV->GetRenderTargetData(D, s, m));
    OK(m->lpVtbl->LockRect(m, &l, NULL, D3DLOCK_READONLY));
    for (UINT y = 0; y < h; y++) memcpy(out + y * w, (const uint8_t *)l.pBits + y * (UINT)l.Pitch, w * 4u);
    m->lpVtbl->UnlockRect(m);
    m->lpVtbl->Release(m);
}

/* Valor dos RGBA8 com número de 24 bits (C24F92C0): em degraus de 2^-24. */
static double packed(uint32_t c)
{
    return ((double)(c & 255) * 65536.0 + (double)(c >> 8 & 255) * 256.0 + (double)(c >> 16 & 255)) * ((c >> 24) > 127 ? 1.0 : -1.0);
}

static uint32_t g_done, g_refused;
typedef struct { uint32_t ps; UINT sw, sh, w, h, levels, level; int cube; } scenario;

static void compare(const scenario *s, int conv, int linear, int noise)
{
    const int id = vk2_quad_find(s->ps, s->ps == 0x14639B32u ? 67 : s->ps == 0xC24F92C0u ? 637 : s->ps == 0x2E7C75F4u ? 237 : s->ps == 0xB0A8DCA8u ? 252 : s->ps == 0x4BF1D23Cu ? 97 : 48);
    CHECK(id >= 0);
    const DWORD *vc = shader(0, vk2_quad_ids[id].vs), *pc = shader(1, s->ps);
    if (!vc || !pc) { printf("  %-28s PS %08X não está neste manifesto\n", vk2_quad_ids[id].name, (unsigned)s->ps); return; }
    IDirect3DVertexShader9 *vs;
    IDirect3DPixelShader9 *ps;
    OK(DV->CreateVertexShader(D, vc, &vs));
    OK(DV->CreatePixelShader(D, pc, &ps));
    IDirect3DTexture9 *src, *t2 = NULL;
    IDirect3DCubeTexture9 *t6 = NULL;
    IDirect3DSurface9 *rt;
    D3DLOCKED_RECT l;
    OK(DV->CreateTexture(D, s->sw, s->sh, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &src, NULL));
    OK(src->lpVtbl->LockRect(src, 0, &l, NULL, 0));
    for (UINT y = 0; y < s->sh; y++)
        for (UINT x = 0; x < s->sw; x++) {
            uint32_t c = rnd();
            if (!noise) c = (x * 255 / s->sw) | (y * 255 / s->sh) << 8 | ((x + y) & 255) << 16 | (x & 1 ? 0xFF000000u : 0xC0000000u);
            memcpy((uint8_t *)l.pBits + y * (UINT)l.Pitch + x * 4, &c, 4);
        }
    src->lpVtbl->UnlockRect(src, 0);
    if (s->cube) {
        OK(DV->CreateCubeTexture(D, s->w << s->level, s->levels, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t6, NULL));
        OK(t6->lpVtbl->GetCubeMapSurface(t6, D3DCUBEMAP_FACE_POSITIVE_Z, s->level, &rt));
    } else {
        OK(DV->CreateTexture(D, s->w << s->level, s->h << s->level, s->levels, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t2, NULL));
        OK(t2->lpVtbl->GetSurfaceLevel(t2, s->level, &rt));
    }
    OK(DV->SetRenderTarget(D, 0, rt));
    OK(DV->SetDepthStencilSurface(D, NULL));
    OK(DV->SetVertexShader(D, vs));
    OK(DV->SetPixelShader(D, ps));
    OK(DV->SetTexture(D, 0, (IDirect3DBaseTexture9 *)src));
    const DWORD f = linear ? D3DTEXF_LINEAR : D3DTEXF_POINT;
    OK(DV->SetSamplerState(D, 0, D3DSAMP_MINFILTER, f));
    OK(DV->SetSamplerState(D, 0, D3DSAMP_MAGFILTER, f));
    OK(DV->SetSamplerState(D, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP));
    OK(DV->SetSamplerState(D, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP));
    const float iw = 1.0f / (float)s->sw, ih = 1.0f / (float)s->sh;
    /* gXfScreen.zw: um texel da origem na luminância da cena; um pixel do destino (4 texels da origem) na média 4x4 */
    const int avg = s->ps == 0xC24F92C0u;
    const float vk[3][4] = {{(float)s->sw, (float)s->sh, avg ? 1.0f / (float)s->w : iw, avg ? 1.0f / (float)s->h : ih}, {0, 0, 0, 0}, {1, 1, 0, 0}};
    const float box[4][4] = {{-0.5f * iw, -0.5f * ih, 0, 0}, {0.5f * iw, -0.5f * ih, 0, 0}, {-0.5f * iw, 0.5f * ih, 0, 0}, {0.5f * iw, 0.5f * ih, 0, 0}};
    const float dec[4] = {2.0f, 2.0f, 2.0f, 2.0f};
    OK(DV->SetVertexShaderConstantF(D, 0, vk[0], 3));
    OK(DV->SetPixelShaderConstantF(D, 0, s->ps == 0xB0A8DCA8u ? box[0] : dec, s->ps == 0xB0A8DCA8u ? 4 : 1));

    uint32_t *a = malloc(s->w * s->h * 8u), *b = a + s->w * s->h;
    vk_image *im = ((vk_surface *)rt)->img;
    CHECK(im->stor_views != NULL);
    /* referência: sem a vista gravável o draw segue pelo passe (a vista de alvo é criada antes) */
    vk2_image_rt_view(V, im, ((vk_surface *)rt)->layer, s->level);
    VkImageView *sv = im->stor_views;
    uint32_t c0 = V->tm.computes, nd, big, flat;
    int num;
    double wn;
    im->stor_views = NULL;
    OK(DV->Clear(D, 0, NULL, D3DCLEAR_TARGET, 0xFF112233u, 1, 0));
    quad(s->w, s->h, conv, 1.0f);
    read_back(rt, s->w, s->h, a);
    im->stor_views = sv;
    CHECK_EQ_U32(V->tm.computes, c0);
    OK(DV->Clear(D, 0, NULL, D3DCLEAR_TARGET, 0xFF445566u, 1, 0));
    quad(s->w, s->h, conv, 1.0f);
    if (V->tm.computes == c0) {   /* só pode recusar por causa do filtro de ponto */
        printf("  %-28s %3ux%-3u -> %3ux%-3u %s ponto : recusado, a amostra cai na divisa de dois texels\n", vk2_quad_ids[id].name, s->sw, s->sh, s->w, s->h, conv ? "uv " : "pos");
        CHECK(!linear);
        g_refused++;
        goto end;
    }
    g_done++;
    read_back(rt, s->w, s->h, b);

    num = s->ps == 0xC24F92C0u || s->ps == 0x2E7C75F4u;
    nd = big = 0;
    flat = 1;
    wn = 0;
    for (UINT i = 0; i < s->w * s->h; i++) {
        flat &= a[i] == a[0];
        if (num) {
            const double d = fabs(packed(a[i]) - packed(b[i]));
            nd += a[i] != b[i];
            if (d > wn) wn = d;
        } else
            for (int k = 0; k < 32; k += 8) {
                const int d = abs((int)(a[i] >> k & 255) - (int)(b[i] >> k & 255));
                nd += d != 0;
                if ((uint32_t)d > big) big = (uint32_t)d;
            }
    }
    CHECK(!flat || s->w * s->h < 4);   /* a referência tem de ter imagem */
    if (num) printf("  %-28s %3ux%-3u -> %3ux%-3u %s %s %s: %u de %u pixels diferentes, no máximo %.0f / 2^24\n", vk2_quad_ids[id].name, s->sw, s->sh, s->w, s->h,
                    conv ? "uv " : "pos", linear ? "linear" : "ponto ", noise ? "ruído" : "rampa", nd, s->w * s->h, wn);
    else printf("  %-28s %3ux%-3u -> %3ux%-3u %s %s %s: %u de %u canais diferentes, no máximo %u/255\n", vk2_quad_ids[id].name, s->sw, s->sh, s->w, s->h,
                conv ? "uv " : "pos", linear ? "linear" : "ponto ", noise ? "ruído" : "rampa", nd, s->w * s->h * 4u, big);
    CHECK_EQ_U32(nd, 0);   /* idêntico; o que não sai idêntico é recusado */
end:
    free(a);
    OK(DV->SetTexture(D, 0, NULL));
    IDirect3DSurface9 *bb;
    OK(DV->GetBackBuffer(D, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb));
    OK(DV->SetRenderTarget(D, 0, bb));
    bb->lpVtbl->Release(bb);
    rt->lpVtbl->Release(rt);
    if (t2) t2->lpVtbl->Release(t2);
    if (t6) t6->lpVtbl->Release(t6);
    src->lpVtbl->Release(src);
    vs->lpVtbl->Release(vs);
    ps->lpVtbl->Release(ps);
}

/* vs_3_0 posição passa direto; ps_3_0 cor fixa c0 */
static const DWORD k_vs[] = {0xFFFE0300u, 0x0200001Fu, 0x80000000u, 0x900F0000u, 0x0200001Fu, 0x80000000u, 0xE00F0000u,
                             0x02000001u, 0xE00F0000u, 0x90E40000u, 0x0000FFFFu};
static const DWORD k_ps[] = {0xFFFF0300u, 0x02000001u, 0x800F0800u, 0xA0E40000u, 0x0000FFFFu};

static void solid(D3DCOLOR c, float x1)
{
    const float f[4] = {(float)(c >> 16 & 255) / 255.f, (float)(c >> 8 & 255) / 255.f, (float)(c & 255) / 255.f, (float)(c >> 24) / 255.f};
    OK(DV->SetPixelShaderConstantF(D, 0, f, 1));
    quad(64, 64, 0, x1);   /* z = 0,5 */
}

static void expect(const char *what, IDirect3DSurface9 *s, UINT x, UINT y, D3DCOLOR want)
{
    static uint32_t px[64 * 64];
    read_back(s, 64, 64, px);
    if (px[y * 64 + x] != want) printf("%s (%u,%u): %08X, esperado %08X\n", what, x, y, (unsigned)px[y * 64 + x], (unsigned)want);
    CHECK(px[y * 64 + x] == want);
}

static void depth_drop(void)
{
    const char *e = getenv("RE5VK2_DS_DROP");
    const int on = !(e && *e == '0');
    IDirect3DVertexShader9 *vs;
    IDirect3DPixelShader9 *ps;
    IDirect3DTexture9 *t[2];
    IDirect3DSurface9 *s[2], *z, *z2, *z3, *zs;
    OK(DV->CreateVertexShader(D, k_vs, &vs));
    OK(DV->CreatePixelShader(D, k_ps, &ps));
    for (int i = 0; i < 2; i++) {
        OK(DV->CreateTexture(D, 64, 64, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t[i], NULL));
        OK(t[i]->lpVtbl->GetSurfaceLevel(t[i], 0, &s[i]));
    }
    OK(DV->CreateDepthStencilSurface(D, 128, 128, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &z, NULL));   /* maior que o alvo, como no jogo */
    OK(DV->CreateDepthStencilSurface(D, 64, 64, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &z2, NULL));
    OK(DV->CreateDepthStencilSurface(D, 64, 64, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &z3, NULL));
    OK(DV->CreateDepthStencilSurface(D, 32, 32, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &zs, NULL));
    OK(DV->SetVertexShader(D, vs));
    OK(DV->SetPixelShader(D, ps));
    uint32_t np[4];
    for (int f = 0; f < 4; f++) {
        const uint32_t p0 = V->tm.passes, d0 = V->tm.ds_drop;
        /* profundidade da cena: 0,4 em tudo (quad em z = 0,5 fica atrás) */
        OK(DV->SetRenderTarget(D, 0, s[0]));
        OK(DV->SetDepthStencilSurface(D, z));
        OK(DV->Clear(D, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000u, 0.4f, 0));
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, TRUE));
        solid(0xFFFF0000u, 1.0f);                                  /* atrás: não aparece */
        /* textura de efeito: outro alvo, a mesma profundidade presa, sem teste: passe sem ela */
        OK(DV->SetRenderTarget(D, 0, s[1]));
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, FALSE));
        OK(DV->Clear(D, 0, NULL, D3DCLEAR_TARGET, 0xFF0000FFu, 1, 0));
        solid(0xFF00FF00u, 0.0f);                                  /* metade esquerda */
        CHECK_EQ_U32(V->tm.ds_drop - d0, on && f < 2);             /* o quadro 1 ensina que este alvo usa a profundidade: não tenta mais */
        OK(DV->SetDepthStencilSurface(D, z2));                     /* troca que ninguém usa: não precisa de outro passe */
        solid(0xFF00FFFFu, -0.5f);                                 /* quarto esquerdo */
        OK(DV->SetDepthStencilSurface(D, z));
        if (f == 1) {                                              /* um draw no meio usa a profundidade */
            OK(DV->SetRenderState(D, D3DRS_ZENABLE, TRUE));
            solid(0xFFFFFFFFu, 1.0f);                              /* atrás de 0,4 */
            OK(DV->SetRenderState(D, D3DRS_ZENABLE, FALSE));
        }
        /* de volta à cena: a profundidade continua valendo */
        OK(DV->SetRenderTarget(D, 0, s[0]));
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, TRUE));
        solid(0xFFFFFFFFu, 1.0f);
        np[f] = V->tm.passes - p0;
        /* limpar só a profundidade no meio de um passe que abriu sem ela */
        OK(DV->SetRenderTarget(D, 0, s[1]));
        OK(DV->SetDepthStencilSurface(D, z2));
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, FALSE));
        solid(0xFF0000FFu, -0.75f);
        OK(DV->Clear(D, 0, NULL, D3DCLEAR_ZBUFFER, 0, 0.6f, 0));
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, TRUE));
        solid(0xFF808080u, -0.875f);                               /* na frente de 0,6 */
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, FALSE));
        expect("cena", s[0], 32, 32, 0xFF000000u);
        expect("efeito, direita", s[1], 60, 5, 0xFF0000FFu);
        expect("efeito, esquerda", s[1], 24, 40, 0xFF00FF00u);
        expect("efeito, quarto", s[1], 12, 40, 0xFF00FFFFu);
        expect("efeito, oitavo", s[1], 6, 40, 0xFF0000FFu);
        expect("depois do Clear", s[1], 1, 40, 0xFF808080u);
    }
    printf("RE5VK2_DS_DROP=%d: passes por quadro no trecho medido: %u %u %u %u\n", on, np[0], np[1], np[2], np[3]);
    CHECK_EQ_U32(np[0], on ? 3 : 4);
    CHECK(np[1] <= 5 && np[2] == 4 && np[3] == 4);                 /* errar a previsão custa uma vez */
    /* o caso das texturas de efeito: cor e profundidade limpas juntas, desenho sem teste; depois outro alvo usa essa profundidade */
    for (int f = 0; f < 3; f++) {
        const uint32_t d2 = V->tm.ds_drop;
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, FALSE));
        OK(DV->SetDepthStencilSurface(D, NULL));
        OK(DV->SetRenderTarget(D, 0, s[1]));
        OK(DV->SetDepthStencilSurface(D, z3));
        OK(DV->Clear(D, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xFF0000FFu, f == 1 ? 0.6f : 0.4f, 7));
        solid(0xFF00FF00u, 0.0f);
        solid(0xFF00FFFFu, -0.5f);
        CHECK_EQ_U32(V->tm.ds_drop - d2, on);
        OK(DV->SetRenderTarget(D, 0, s[0]));
        OK(DV->Clear(D, 0, NULL, D3DCLEAR_TARGET, 0xFF000000u, 1, 0));
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, TRUE));
        solid(0xFFABCDEFu, 1.0f);                                  /* z = 0,5: só aparece no quadro em que limpou com 0,6 */
        OK(DV->SetRenderState(D, D3DRS_ZENABLE, FALSE));
        expect("profundidade limpa e não usada", s[0], 32, 32, f == 1 ? 0xFFABCDEFu : 0xFF000000u);
        expect("efeito 2, direita", s[1], 60, 5, 0xFF0000FFu);
        expect("efeito 2, esquerda", s[1], 24, 40, 0xFF00FF00u);
        expect("efeito 2, quarto", s[1], 12, 40, 0xFF00FFFFu);
    }
    /* profundidade menor que o alvo limita a área: segue presa */
    const uint32_t d1 = V->tm.ds_drop;
    OK(DV->SetDepthStencilSurface(D, NULL));
    OK(DV->SetRenderTarget(D, 0, s[0]));
    OK(DV->SetDepthStencilSurface(D, zs));
    solid(0xFF123456u, 1.0f);
    CHECK_EQ_U32(V->tm.ds_drop, d1);
    expect("área limitada, dentro", s[0], 10, 10, 0xFF123456u);
    OK(DV->SetDepthStencilSurface(D, NULL));
}

int main(void)
{
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { printf("pulado: SDL sem vídeo\n"); return SKIP; }
    SDL_Window *w = SDL_CreateWindow("test_vk2_quad_gpu", 0, 0, 128, 128, SDL_WINDOW_HIDDEN);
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
    const uint32_t v[14] = {128, 128, D3DFMT_X8R8G8B8, 1, 0, 0, D3DSWAPEFFECT_DISCARD, GUEST_HWND, 1, 1, D3DFMT_D24S8, 0, 0, D3DPRESENT_INTERVAL_IMMEDIATE};
    memset(re5_g2h(mem), 0, 256);
    for (int i = 0; i < 14; i++) wr32(mem + 4u * (uint32_t)i, v[i]);
    const uint32_t cd[6] = {0, D3DDEVTYPE_HAL, GUEST_HWND, D3DCREATE_HARDWARE_VERTEXPROCESSING, mem, mem + 128};
    uint32_t hr = vcall(d3d, 16, 6, cd);
    if (hr != D3D_OK) { printf("pulado: CreateDevice -> 0x%08X\n", hr); return SKIP; }
    D = re5_d3d9_host_object(rd32(mem + 128));
    V = (vk_device *)D;

    static const D3DVERTEXELEMENT9 el[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0}, {0, 12, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
                                           {0, 16, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, D3DDECL_END()};
    IDirect3DVertexDeclaration9 *decl;
    OK(DV->CreateVertexDeclaration(D, el, &decl));
    OK(DV->SetVertexDeclaration(D, decl));
    OK(DV->CreateVertexBuffer(D, 2048 * 24, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &g_vb, NULL));
    OK(DV->SetStreamSource(D, 0, g_vb, 0, 24));
    OK(DV->SetRenderState(D, D3DRS_CULLMODE, D3DCULL_NONE));
    OK(DV->SetRenderState(D, D3DRS_ZENABLE, FALSE));
    OK(DV->BeginScene(D));

    const char *mp = getenv("RE5VK2_TEST_SHADERS");
    FILE *f = mp && *mp ? fopen(mp, "rb") : NULL;
    if (f) {
        fseek(f, 0, SEEK_END);
        g_man_n = (size_t)ftell(f);
        rewind(f);
        g_man = malloc(g_man_n);
        CHECK(g_man && fread(g_man, 1, g_man_n, f) == g_man_n);
        fclose(f);
        static const scenario sc[] = {
            {0x14639B32u, 256, 256, 256, 256, 9, 0, 0}, {0x2E7C75F4u, 640, 360, 160, 90, 1, 0, 0}, {0x44BD752Eu, 160, 90, 64, 64, 1, 0, 0},
            {0xC24F92C0u, 64, 64, 16, 16, 1, 0, 0},     {0xC24F92C0u, 16, 16, 4, 4, 1, 0, 0},      {0xB0A8DCA8u, 128, 128, 64, 64, 8, 1, 1},
            {0xB0A8DCA8u, 128, 128, 2, 2, 8, 6, 1},     {0x4BF1D23Cu, 128, 128, 128, 128, 8, 0, 1}, {0x5B351147u, 320, 180, 160, 90, 1, 0, 0}};
        for (size_t i = 0; i < sizeof sc / sizeof sc[0]; i++)
            for (int k = 0; k < 8; k++) compare(&sc[i], k & 1, k >> 1 & 1, k >> 2);
        printf("convertidos %u, recusados %u\n", g_done, g_refused);
        CHECK(g_done >= 40 && g_refused);
    } else printf("sem RE5VK2_TEST_SHADERS: a comparação com os shaders do jogo não rodou\n");
    if (V->props.vendorID) printf("GPU: %s\n", V->props.deviceName);
    depth_drop();
    CHECK_DONE();
}
