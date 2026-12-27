/*
 * d3d9.c - Direct3D 9: ponte COM para o Direct3D do host (Fase 4, etapa 4.2;
 * decisão D4). Ver re5/d3d9_bridge.h para o modelo de objeto.
 *
 *   - as vtables (uma por interface, compartilhada por todos os objetos daquele
 *     tipo) são thunks stdcall gerados por scripts/gen_d3d9_bridge.py a partir
 *     do d3d9.h: os métodos de tipos planos são repassados automaticamente; o
 *     resto tem handler aqui ou aborta com o nome (D8);
 *   - o mesmo objeto do host é sempre o mesmo objeto do guest (GetBackBuffer
 *     duas vezes, GetTexture, GetDevice): um hash host -> objeto. A contagem de
 *     referências é do objeto-sombra, e cada referência do guest é uma do host;
 *     na última Release o objeto-sombra é liberado;
 *   - Lock/Unlock: o guest escreve num buffer-sombra na memória do guest,
 *     copiado para a memória do host no Unlock. Vertex/index buffers têm uma
 *     sombra persistente do tamanho do buffer: o que o guest escreveu fica
 *     nela, então travas sem DISCARD não leem a memória do host (muitas vezes
 *     write-combined). Texturas e superfícies ganham um bloco por trava,
 *     preenchido a partir do host;
 *   - D3DPRESENT_PARAMETERS e D3DDEVICE_CREATION_PARAMETERS levam HWND: o do
 *     guest (falso, do user32) vira a janela do host pelo backend;
 *   - Present solta o lock do guest durante a espera do host (D5).
 *
 * Tudo aqui roda com o lock do guest; o estado da ponte não tem lock próprio.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "re5/fast_tls.h"
#include "re5/shadow_mark.h"
#include "re5/shadow_pages.h"
#include "re5/stream_copy.h"
#include "re5/coldebug.h"
#include "re5/guest_base.h"
#include "re5/lan_menu.h"
#include "re5/steam_lan.h"
#include "re5/touch_ui.h"
#include "re5/perf_hint.h"
#include "re5/d3d9_bridge.h"
#include "re5/game_clock.h"
#include "re5/stats.h"
#include "re5/user32.h"
#include "kernel32_internal.h"
#include "dxt_decode.h"

#if defined(RE5_HOST_WINDOWS)
#include <windows.h>
#endif
#include <d3d9.h>

#ifndef HEAP_ZERO_MEMORY
#define HEAP_ZERO_MEMORY 0x08u
#endif

#define D9_MAGIC    0x39443344u   /* 'D3D9' */
#define D9_OBJ_SIZE 16u

/* Usados pela tabela gerada (definidos mais abaixo). */
static void *d9_self(CPU *c, int kind);
static void *d9_in(uint32_t va, int kind, const char *what);
static void d9_out(uint32_t pp, int ok, void *host, int kind);

static void *d9_ptr(uint32_t va) { return va ? re5_g2h(va) : NULL; }

static float d9_f32(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

static HANDLE *d9_no_shared(uint32_t va, const char *what)
{
    if (va) re5_fatal("d3d9", "%s com pSharedHandle (recurso compartilhado) sem implementação", what);
    return NULL;
}

#include "re5_d3d9_methods.inc"

/* ---- objetos ---- */

typedef struct {
    uint32_t sub;        /* texturas: nível + 32 * face; buffers e superfícies: 0 */
    uint32_t guest;      /* o que o guest recebeu */
    uint8_t *host;       /* o que o Direct3D do host deu */
    uint32_t pitch, row_bytes, rows, flags;
    uint32_t slices, slice_pitch;   /* volumes: fatias de `rows` linhas; o resto: 1 */
    int      owned;      /* 1: bloco só desta trava (texturas); 0: dentro da sombra do buffer */
    int      direct;     /* o host deu memória do próprio guest: nada a copiar no Unlock */
    /* Fallback DXT -> RGBA8 */
    uint32_t dxt_orig_format, dxt_fallback_fmt;
    uint32_t dxt_region_w, dxt_region_h;
    uint32_t dxt_region_left, dxt_region_top;
    uint32_t dxt_guest_pitch, dxt_guest_rows;
    uint32_t dxt_shadow_idx;
} d9_lock;

typedef struct {
    uint32_t  orig_format;   /* D3DFMT_DXT1, DXT3, DXT5, ou 0 se nativo */
    uint32_t  fallback_fmt;  /* D3DFMT_A8B8G8R8, D3DFMT_A8R8G8B8 ou (DXT1) D3DFMT_A1R5G5B5 */
    uint32_t  width, height;
    uint32_t  levels, faces;
    uint8_t **levels_data;   /* faces * levels buffers com os dados brutos DXT */
    uint32_t *levels_size;
} d9_dxt_shadow;

typedef struct d9_obj {
    IUnknown       *host;
    uint32_t        guest, handle;
    d9_kind         kind;
    uint32_t        refs;                  /* referências que o guest tem */
    struct d9_obj  *hnext;                 /* hash host -> objeto */
    uint32_t        shadow, shadow_size;   /* vertex/index buffer */
    uint8_t         marked, discards, unmarks;   /* TRACK_*; DISCARDs seguidos; vezes que saiu */
    uint8_t         heavy;                       /* Unlocks seguidos em que o jogo escreveu muito */
    d9_lock        *locks;
    uint32_t        nlocks, caplocks;
    uint32_t        focus_hwnd, behavior;  /* device: o que o guest passou ao CreateDevice */
    d9_dxt_shadow  *dxt;                   /* aponta para dxt_storage (ou do pai se surface) */
    d9_dxt_shadow   dxt_storage;           /* armazenamento para Texture e CubeTexture */
    uint32_t        dxt_surface_sub;       /* subresource herdado da textura pai (se surface) */
    uint32_t        q_issued;              /* consulta: g_presents + 1 no Issue(END); 0 = nunca */
    int8_t          q_event_cached;        /* 0 = desconhecido, 1 = D3DQUERYTYPE_EVENT, -1 = outro */
} d9_obj;

#define D9_HASH 4096u
static d9_obj *g_hash[D9_HASH];
static uint32_t g_vtables[D9K_COUNT];
static uint32_t g_live, g_presents;
static const re5_d3d9_backend *g_backend;

static const re5_d3d9_backend *backend(void)
{
    if (!g_backend) g_backend = re5_d3d9_host_backend();
    return g_backend;
}

void re5_d3d9_set_backend(const re5_d3d9_backend *b) { g_backend = b; }
uint32_t re5_d3d9_present_count(void) { return g_presents; }
uint32_t re5_d3d9_live_objects(void) { return g_live; }

static uint32_t heap(void) { return k32_process_heap(); }

static uint32_t hash_of(const void *p)
{
    uintptr_t v = (uintptr_t)p;
    return (uint32_t)((v >> 4) ^ (v >> 16) ^ (v >> 28)) & (D9_HASH - 1u);
}

static const char *kind_name(int kind)
{
    for (uint32_t i = 0; i < D9_IFACE_COUNT; i++)
        if ((int)k_d9_ifaces[i].kind == kind) return k_d9_ifaces[i].iface;
    return "?";
}

/* Um parâmetro do tipo `want` aceita um objeto do tipo `have`? */
static int kind_accepts(int want, int have)
{
    if (want == have) return 1;
    int texture = have == D9K_TEXTURE || have == D9K_CUBETEXTURE || have == D9K_VOLUMETEXTURE;
    if (want == D9K_BASETEXTURE) return texture;
    if (want == D9K_RESOURCE)
        return texture || have == D9K_SURFACE || have == D9K_VERTEXBUFFER || have == D9K_INDEXBUFFER;
    return 0;
}

/* Objetos já validados (va de objeto-sombra vivo): o re5_mem_is_mapped pega o mutex global da
 * memória do guest e percorre as regiões, e o obj_of roda em toda chamada D3D9 (this e
 * argumentos, ~1 milhão por segundo na thread de render; RE5_PROFILE, 2026-11-03). Com o va
 * aqui, só ele é pulado: a mágica e o handle continuam conferidos. O d9_retire tira o va antes
 * de liberar a memória do objeto. Mapeamento direto, uma palavra por entrada (atômica). */
#define D9_OK_CACHE 256u
static uint32_t g_ok_va[D9_OK_CACHE];

static uint32_t ok_slot(uint32_t va) { return (va >> 4) & (D9_OK_CACHE - 1u); }

/* Cache por thread dos últimos objetos resolvidos (a thread de render chama o D3D9 ~1 milhão de vezes por segundo,
 * quase sempre com o mesmo `this`, o device): pula a leitura da mágica e do handle e a consulta à tabela de
 * handles. Vale enquanto g_retire_gen não mudar: o d9_retire o incrementa ANTES de liberar qualquer objeto, e a
 * entrada guarda a geração lida ANTES da validação (uma liberação no meio a invalida). */
#define D9_TL_CACHE 8u
static uint32_t g_retire_gen;
/* Por thread, uma só leitura de TLS (fast_tls.h: no MinGW o __thread vira __emutls_get_address, que custava ~12% das
 * amostras dos handlers com três variáveis separadas); a estrutura é alocada na primeira chamada da thread. */
typedef struct { uint32_t va, gen; d9_obj *o; } d9_tl_ent;
typedef struct { d9_tl_ent e[D9_TL_CACHE]; } d9_tl_cache;
RE5_TLS_PTR(d9_tl_cache *, t_tl)

static d9_obj *obj_of_slow(uint32_t va);

static d9_obj *obj_of(uint32_t va)
{
    if (!va) return NULL;
    static int tl_on = -1;   /* RE5_D9_TLCACHE=0 desliga (A/B) */
    if (tl_on < 0) { const char *e = getenv("RE5_D9_TLCACHE"); tl_on = !(e && *e == '0'); }
    if (!tl_on) return obj_of_slow(va);
    d9_tl_cache *tc = t_tl_get();
    if (__builtin_expect(!tc, 0)) {
        tc = calloc(1, sizeof *tc);   /* uma por thread, nunca liberada (vive até o fim da thread) */
        if (!tc) return obj_of_slow(va);
        t_tl_set(tc);
    }
    d9_tl_ent *te = &tc->e[(va >> 4) & (D9_TL_CACHE - 1u)];
    uint32_t gen = __atomic_load_n(&g_retire_gen, __ATOMIC_ACQUIRE);
    if (te->va == va && te->gen == gen) return te->o;
    d9_obj *o = obj_of_slow(va);
    if (o) {
        te->va = va;
        te->gen = gen;
        te->o = o;
    }
    return o;
}

static d9_obj *obj_of_slow(uint32_t va)
{
    if (!va) return NULL;
    uint32_t k = ok_slot(va);
    int known = __atomic_load_n(&g_ok_va[k], __ATOMIC_ACQUIRE) == va;
    if (!known && !re5_mem_is_mapped(va, D9_OBJ_SIZE)) return NULL;
    if (rd32(va + 12) != D9_MAGIC) return NULL;
    d9_obj *o = re5_handle_get(rd32(va + 4), RE5_H_COM);
    if (!o || o->guest != va) return NULL;
    if (!known) __atomic_store_n(&g_ok_va[k], va, __ATOMIC_RELEASE);
    return o;
}

void *re5_d3d9_host_object(uint32_t guest_obj)
{
    d9_obj *o = obj_of(guest_obj);
    return o ? o->host : NULL;
}

static uint32_t vtable_of(int kind);

/* Objeto do guest para um objeto do host que acabou de dar uma referência. */
static uint32_t d9_wrap(void *host, int kind)
{
    if (!host) return 0;
    if (kind == D9K_BASETEXTURE) {
        IDirect3DBaseTexture9 *t = host;
        switch (t->lpVtbl->GetType(t)) {
        case D3DRTYPE_TEXTURE: kind = D9K_TEXTURE; break;
        case D3DRTYPE_CUBETEXTURE: kind = D9K_CUBETEXTURE; break;
        case D3DRTYPE_VOLUMETEXTURE: kind = D9K_VOLUMETEXTURE; break;
        default: re5_fatal("d3d9", "textura do host %p com tipo de recurso desconhecido", host);
        }
    }
    if (kind < 0 || kind >= D9K_COUNT) re5_fatal("d3d9", "objeto do host %p pedido como %s", host, kind_name(kind));
    uint32_t h = hash_of(host);
    for (d9_obj *o = g_hash[h]; o; o = o->hnext) {
        if (o->host != host) continue;
        if ((int)o->kind != kind)
            re5_fatal("d3d9", "objeto do host %p é %s no guest, agora pedido como %s", host, kind_name(o->kind),
                      kind_name(kind));
        o->refs++;
        return o->guest;
    }
    d9_obj *o = calloc(1, sizeof *o);
    if (!o) re5_fatal("d3d9", "sem memória");
    o->host = host;
    o->kind = (d9_kind)kind;
    o->refs = 1;
    o->guest = k32_heap_alloc(heap(), 0, D9_OBJ_SIZE);
    if (!o->guest) re5_fatal("d3d9", "sem memória do guest para um %s", kind_name(kind));
    o->handle = re5_handle_new(RE5_H_COM, o, NULL);
    wr32(o->guest, vtable_of(kind));
    wr32(o->guest + 4, o->handle);
    wr32(o->guest + 8, (uint32_t)kind);
    wr32(o->guest + 12, D9_MAGIC);
    o->hnext = g_hash[h];
    g_hash[h] = o;
    g_live++;
    return o->guest;
}

/* Última referência do guest: o objeto-sombra some (o do host já recebeu a Release). */
static void d9_retire(d9_obj *o)
{
    if (o->nlocks)
        RE5_WARN("d3d9", "%s 0x%08X liberado com %u trava(s) aberta(s)", kind_name(o->kind), o->guest, o->nlocks);
    for (uint32_t i = 0; i < o->nlocks; i++)
        if (o->locks[i].owned) k32_heap_free(heap(), o->locks[i].guest);
    if (o->shadow) k32_heap_free(heap(), o->shadow);
    if (o->dxt_storage.levels_data) {
        uint32_t total = o->dxt_storage.faces * o->dxt_storage.levels;
        for (uint32_t i = 0; i < total; i++) free(o->dxt_storage.levels_data[i]);
        free(o->dxt_storage.levels_data);
        free(o->dxt_storage.levels_size);
    }
    for (d9_obj **p = &g_hash[hash_of(o->host)]; *p; p = &(*p)->hnext) {
        if (*p == o) {
            *p = o->hnext;
            break;
        }
    }
    __atomic_fetch_add(&g_retire_gen, 1u, __ATOMIC_ACQ_REL);   /* invalida os caches por thread do obj_of */
    re5_handle_close(o->handle);
    wr32(o->guest + 12, 0);   /* um this velho passa a ser recusado por obj_of */
    uint32_t k = ok_slot(o->guest);   /* antes de a memória poder ser devolvida */
    uint32_t want = o->guest;
    __atomic_compare_exchange_n(&g_ok_va[k], &want, 0u, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    k32_heap_free(heap(), o->guest);
    free(o->locks);
    free(o);
    g_live--;
}

static RE5_NORETURN void not_ours(CPU *c, int kind, const d9_obj *o)
{
    const re5_thunk *t = re5_thunk_current();
    re5_fatal("d3d9", "%s: this=0x%08X não é um %s da ponte (é %s)", t ? t->name : "?", re5_arg(c, 0),
              kind_name(kind), o ? kind_name(o->kind) : "desconhecido");
}

static d9_obj *self_obj(CPU *c, int kind)
{
    d9_obj *o = obj_of(re5_arg(c, 0));
    if (!o || !kind_accepts(kind, o->kind)) not_ours(c, kind, o);
    return o;
}

static d9_obj *any_obj(CPU *c)
{
    d9_obj *o = obj_of(re5_arg(c, 0));
    if (!o) not_ours(c, -1, NULL);
    return o;
}

static void *d9_self(CPU *c, int kind) { return self_obj(c, kind)->host; }

static void *d9_in(uint32_t va, int kind, const char *what)
{
    if (!va) return NULL;
    d9_obj *o = obj_of(va);
    if (!o) re5_fatal("d3d9", "%s: 0x%08X não é um objeto D3D9 da ponte", what, va);
    if (!kind_accepts(kind, o->kind))
        re5_fatal("d3d9", "%s: 0x%08X é %s, esperado %s", what, va, kind_name(o->kind), kind_name(kind));
    return o->host;
}

static void d9_out(uint32_t pp, int ok, void *host, int kind)
{
    if (pp) wr32(pp, ok && host ? d9_wrap(host, kind) : 0);
}

/* ---- IUnknown (todas as interfaces) ---- */

static const uint32_t k_iid_unknown[11] = {0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46};

static int guid_is(const uint8_t g[16], const uint32_t v[11])
{
    uint8_t b[16];
    uint32_t d1 = v[0];
    uint16_t d2 = (uint16_t)v[1], d3 = (uint16_t)v[2];
    memcpy(b, &d1, 4);
    memcpy(b + 4, &d2, 2);
    memcpy(b + 6, &d3, 2);
    for (int i = 0; i < 8; i++) b[8 + i] = (uint8_t)v[3 + i];
    return memcmp(b, g, 16) == 0;
}

static void guid_text(const uint8_t g[16], char *out, size_t n)
{
    uint32_t d1;
    uint16_t d2, d3;
    memcpy(&d1, g, 4);
    memcpy(&d2, g + 4, 2);
    memcpy(&d3, g + 6, 2);
    snprintf(out, n, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", d1, d2, d3, g[8], g[9], g[10], g[11],
             g[12], g[13], g[14], g[15]);
}

static void i_QueryInterface(CPU *c)
{
    d9_obj *o = any_obj(c);
    uint32_t riid = re5_arg(c, 1), ppv = re5_arg(c, 2);
    if (!ppv || !riid) {
        c->eax = (uint32_t)E_POINTER;
        return;
    }
    const uint8_t *g = re5_g2h(riid);
    int want = -2;
    if (guid_is(g, k_iid_unknown)) want = -1;
    for (uint32_t i = 0; i < D9_IFACE_COUNT && want == -2; i++)
        if (guid_is(g, k_d9_ifaces[i].iid)) want = (int)k_d9_ifaces[i].kind;
    if (want == -2) {
        char s[64];
        guid_text(g, s, sizeof s);
        re5_fatal("d3d9", "%s::QueryInterface(%s) sem implementação", kind_name(o->kind), s);
    }
    if (want == -1 || kind_accepts(want, o->kind)) {   /* a mesma interface ou uma base dela */
        o->host->lpVtbl->AddRef(o->host);
        o->refs++;
        wr32(ppv, o->guest);
        c->eax = (uint32_t)S_OK;
        return;
    }
    /* Outra interface D3D9: quem responde é o host. */
    GUID iid;
    memcpy(&iid, g, sizeof iid);
    void *r = NULL;
    HRESULT hr = o->host->lpVtbl->QueryInterface(o->host, &iid, &r);
    d9_out(ppv, SUCCEEDED(hr), r, want);
    c->eax = (uint32_t)hr;
}

static void i_AddRef(CPU *c)
{
    d9_obj *o = any_obj(c);
    o->host->lpVtbl->AddRef(o->host);
    c->eax = ++o->refs;
}

static void i_Release(CPU *c)
{
    d9_obj *o = any_obj(c);
    if (!o->refs) re5_fatal("d3d9", "%s::Release em 0x%08X sem referência", kind_name(o->kind), o->guest);
    o->host->lpVtbl->Release(o->host);
    c->eax = --o->refs;
    if (!o->refs) d9_retire(o);
}

/* ---- D3DPRESENT_PARAMETERS ---- */

/* Layout do guest: 14 DWORDs; hDeviceWindow (32 bits) em +28. */
#define PP_HWND 28u

/* O Direct3D do host apresenta sempre em janela (sem trocar o modo do monitor);
 * o guest continua vendo Windowed/refresh como pediu, e a tela cheia dele vira
 * uma janela sem bordas do tamanho do monitor (re5_user32_set_fullscreen). Tela cheia exclusiva só com RE5_FULLSCREEN=1: com o jogo ainda em
 * bring-up, uma tela cheia exclusiva travada prendeu o desktop do usuário
 * (2026-10-20, reinício forçado). */
static int force_windowed(void)
{
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("RE5_FULLSCREEN");
        v = !(e && *e && *e != '0');
        RE5_INFO("d3d9", v ? "tela cheia do guest apresentada em janela no host (RE5_FULLSCREEN=1 para exclusiva)"
                           : "RE5_FULLSCREEN: tela cheia exclusiva no host");
    }
    return v;
}

int re5_d3d9_pp_from_guest(uint32_t va, void *host)
{
    D3DPRESENT_PARAMETERS *p = host;
    memset(p, 0, sizeof *p);
    p->BackBufferWidth = rd32(va + 0);
    p->BackBufferHeight = rd32(va + 4);
    p->BackBufferFormat = (D3DFORMAT)rd32(va + 8);
    p->BackBufferCount = rd32(va + 12);
    p->MultiSampleType = (D3DMULTISAMPLE_TYPE)rd32(va + 16);
    p->MultiSampleQuality = rd32(va + 20);
    p->SwapEffect = (D3DSWAPEFFECT)rd32(va + 24);
    uint32_t hwnd = rd32(va + PP_HWND);
    p->hDeviceWindow = NULL;
    if (hwnd && !(p->hDeviceWindow = (HWND)backend()->window(hwnd))) return -1;
    p->Windowed = (BOOL)rd32(va + 32);
    p->EnableAutoDepthStencil = (BOOL)rd32(va + 36);
    p->AutoDepthStencilFormat = (D3DFORMAT)rd32(va + 40);
    p->Flags = rd32(va + 44);
    p->FullScreen_RefreshRateInHz = rd32(va + 48);
    p->PresentationInterval = rd32(va + 52);
    if (force_windowed()) {
        p->Windowed = TRUE;
        p->FullScreen_RefreshRateInHz = 0;
    }
    return 0;
}

void re5_d3d9_pp_to_guest(const void *host, uint32_t va)
{
    const D3DPRESENT_PARAMETERS *p = host;
    wr32(va + 0, p->BackBufferWidth);
    wr32(va + 4, p->BackBufferHeight);
    wr32(va + 8, (uint32_t)p->BackBufferFormat);
    wr32(va + 12, p->BackBufferCount);
    wr32(va + 16, (uint32_t)p->MultiSampleType);
    wr32(va + 20, p->MultiSampleQuality);
    wr32(va + 24, (uint32_t)p->SwapEffect);
    if (!force_windowed()) wr32(va + 32, (uint32_t)p->Windowed);
    wr32(va + 36, (uint32_t)p->EnableAutoDepthStencil);
    wr32(va + 40, (uint32_t)p->AutoDepthStencilFormat);
    wr32(va + 44, p->Flags);
    if (!force_windowed()) wr32(va + 48, p->FullScreen_RefreshRateInHz);
    wr32(va + 52, p->PresentationInterval);
}

static void pp_from_guest_or_die(uint32_t va, D3DPRESENT_PARAMETERS *p, const char *what)
{
    if (re5_d3d9_pp_from_guest(va, p) != 0)
        re5_fatal("d3d9", "%s: a janela 0x%X do guest não tem janela no host (RE5_HEADLESS?)", what,
                  rd32(va + PP_HWND));
}

static HWND host_hwnd(uint32_t hwnd, const char *what)
{
    if (!hwnd) return NULL;
    HWND h = (HWND)backend()->window(hwnd);
    if (!h) re5_fatal("d3d9", "%s: a janela 0x%X do guest não tem janela no host (RE5_HEADLESS?)", what, hwnd);
    return h;
}

/* ---- helpers DXT (fallback para GPUs sem textureCompressionBC, ex.: Mali) ---- */

static inline int is_dxt(D3DFORMAT f)
{
    return f == D3DFMT_DXT1 || f == D3DFMT_DXT2 || f == D3DFMT_DXT3 ||
           f == D3DFMT_DXT4 || f == D3DFMT_DXT5;
}

static inline int dxt_mode(D3DFORMAT f)
{
    if (f == D3DFMT_DXT1) return 1;
    if (f == D3DFMT_DXT2 || f == D3DFMT_DXT3) return 3;
    if (f == D3DFMT_DXT4 || f == D3DFMT_DXT5) return 5;
    return 0;
}

static int force_cpu_dxt(void)
{
    const char *e = getenv("RE5_D3D9_CPU_DXT");
    return e && *e && *e != '0';
}

static int host_supports_format(IDirect3DDevice9 *dev, D3DFORMAT fmt, DWORD usage, D3DRESOURCETYPE rtype)
{
    if (!dev || !dev->lpVtbl || !dev->lpVtbl->GetDirect3D) return 1;
    IDirect3D9 *d3d = NULL;
    if (FAILED(dev->lpVtbl->GetDirect3D(dev, &d3d)) || !d3d) return 1;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DDISPLAYMODE dm;
    memset(&cp, 0, sizeof cp);
    memset(&dm, 0, sizeof dm);
    dev->lpVtbl->GetCreationParameters(dev, &cp);
    d3d->lpVtbl->GetAdapterDisplayMode(d3d, cp.AdapterOrdinal, &dm);
    HRESULT hr = d3d->lpVtbl->CheckDeviceFormat(d3d, cp.AdapterOrdinal, cp.DeviceType, dm.Format, usage, rtype, fmt);
    d3d->lpVtbl->Release(d3d);
    return SUCCEEDED(hr);
}

/* RE5_DXT1_16=0: DXT1 descompactado em RGBA8 como antes; o padrão é A1R5G5B5 (16 bits). */
static int dxt1_16(void)
{
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("RE5_DXT1_16");
        v = !(e && *e == '0');
    }
    return v;
}

static D3DFORMAT get_dxt_fallback_format(IDirect3DDevice9 *dev, DWORD usage, D3DRESOURCETYPE rtype, int dxt1)
{
    if (!dev || !dev->lpVtbl || !dev->lpVtbl->GetDirect3D) return D3DFMT_A8B8G8R8;
    IDirect3D9 *d3d = NULL;
    if (FAILED(dev->lpVtbl->GetDirect3D(dev, &d3d)) || !d3d) return D3DFMT_A8B8G8R8;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DDISPLAYMODE dm;
    memset(&cp, 0, sizeof cp);
    memset(&dm, 0, sizeof dm);
    dev->lpVtbl->GetCreationParameters(dev, &cp);
    d3d->lpVtbl->GetAdapterDisplayMode(d3d, cp.AdapterOrdinal, &dm);
    if (dxt1 && dxt1_16() &&
        SUCCEEDED(d3d->lpVtbl->CheckDeviceFormat(d3d, cp.AdapterOrdinal, cp.DeviceType, dm.Format, usage, rtype, D3DFMT_A1R5G5B5))) {
        d3d->lpVtbl->Release(d3d);
        return D3DFMT_A1R5G5B5;
    }
    /* No Vulkan/Android/Mali, A8B8G8R8 (VK_FORMAT_R8G8B8A8_UNORM) é universal. */
    if (SUCCEEDED(d3d->lpVtbl->CheckDeviceFormat(d3d, cp.AdapterOrdinal, cp.DeviceType, dm.Format, usage, rtype, D3DFMT_A8B8G8R8))) {
        d3d->lpVtbl->Release(d3d);
        return D3DFMT_A8B8G8R8;
    }
    if (SUCCEEDED(d3d->lpVtbl->CheckDeviceFormat(d3d, cp.AdapterOrdinal, cp.DeviceType, dm.Format, usage, rtype, D3DFMT_A8R8G8B8))) {
        d3d->lpVtbl->Release(d3d);
        return D3DFMT_A8R8G8B8;
    }
    d3d->lpVtbl->Release(d3d);
    return D3DFMT_A8B8G8R8;
}

static void d_CheckDeviceFormat(CPU *c)
{
    IDirect3D9 *d3d = d9_self(c, D9K_D3D9);
    uint32_t adapter = re5_arg(c, 1);
    D3DDEVTYPE devtype = (D3DDEVTYPE)re5_arg(c, 2);
    D3DFORMAT adapter_fmt = (D3DFORMAT)re5_arg(c, 3);
    DWORD usage = re5_arg(c, 4);
    D3DRESOURCETYPE rtype = (D3DRESOURCETYPE)re5_arg(c, 5);
    D3DFORMAT check_fmt = (D3DFORMAT)re5_arg(c, 6);

    HRESULT hr = d3d->lpVtbl->CheckDeviceFormat(d3d, adapter, devtype, adapter_fmt, usage, rtype, check_fmt);
    if (FAILED(hr) && is_dxt(check_fmt) && !(usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) &&
        (rtype == D3DRTYPE_TEXTURE || rtype == D3DRTYPE_CUBETEXTURE || rtype == D3DRTYPE_SURFACE)) {
        HRESULT hr_fallback = d3d->lpVtbl->CheckDeviceFormat(d3d, adapter, devtype, adapter_fmt, usage, rtype, D3DFMT_A8B8G8R8);
        if (FAILED(hr_fallback))
            hr_fallback = d3d->lpVtbl->CheckDeviceFormat(d3d, adapter, devtype, adapter_fmt, usage, rtype, D3DFMT_A8R8G8B8);
        if (SUCCEEDED(hr_fallback)) hr = D3D_OK;
    }
    c->eax = (uint32_t)hr;
}

/* ---- Direct3DCreate9 e IDirect3D9 ---- */

static void d_Direct3DCreate9(CPU *c)
{
    uint32_t sdk = re5_arg(c, 0);
    void *d3d = backend()->create9(sdk);
    RE5_INFO("d3d9", "Direct3DCreate9(SDK %u) pelo backend %s -> %s", sdk, backend()->name, d3d ? "ok" : "NULL");
    c->eax = d9_wrap(d3d, D9K_D3D9);
}

static void d_CreateDevice(CPU *c)
{
    IDirect3D9 *d3d = d9_self(c, D9K_D3D9);
    uint32_t adapter = re5_arg(c, 1), type = re5_arg(c, 2), focus = re5_arg(c, 3), flags = re5_arg(c, 4);
    uint32_t ppva = re5_arg(c, 5), out = re5_arg(c, 6);
    if (!ppva || !out) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DPRESENT_PARAMETERS pp;
    pp_from_guest_or_die(ppva, &pp, "IDirect3D9::CreateDevice");
    HWND hfocus = host_hwnd(focus, "IDirect3D9::CreateDevice");
    /* FPU_PRESERVE: sem ele o Direct3D do host muda a precisão do x87 da
     * thread do host. O x87 do guest é emulado (D9) e não sente isso; o pedido
     * do guest é guardado e devolvido em GetCreationParameters. */
    IDirect3DDevice9 *dev = NULL;
    HRESULT hr = d3d->lpVtbl->CreateDevice(d3d, adapter, (D3DDEVTYPE)type, hfocus, flags | D3DCREATE_FPU_PRESERVE,
                                           &pp, &dev);
    re5_d3d9_pp_to_guest(&pp, ppva);
    RE5_INFO("d3d9",
             "CreateDevice(adaptador %u, tipo %u, foco 0x%X, flags 0x%X): %ux%u formato %u, %u back buffer(s), "
             "%s, swap %u, MSAA %u, profundidade %s/%u, intervalo 0x%X (%s; modo real: DXVK_LOG_LEVEL=info) -> 0x%08X",
             adapter, type, focus, flags, pp.BackBufferWidth, pp.BackBufferHeight, (unsigned)pp.BackBufferFormat,
             pp.BackBufferCount,
             rd32(ppva + 32) ? "janela" : force_windowed() ? "tela cheia (no host: janela)" : "tela cheia",
             (unsigned)pp.SwapEffect,
             (unsigned)pp.MultiSampleType, pp.EnableAutoDepthStencil ? "sim" : "não",
             (unsigned)pp.AutoDepthStencilFormat, pp.PresentationInterval,
             pp.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE ? "sem vsync" : "vsync", (uint32_t)hr);
    d9_out(out, SUCCEEDED(hr), dev, D9K_DEVICE);
    uint32_t target_hwnd = rd32(ppva + PP_HWND) ? rd32(ppva + PP_HWND) : focus;
    if (SUCCEEDED(hr) && force_windowed() && target_hwnd) {
        re5_user32_set_fullscreen(target_hwnd, !rd32(ppva + 32), pp.BackBufferWidth, pp.BackBufferHeight);
    }
    if (SUCCEEDED(hr)) {
        d9_obj *o = obj_of(rd32(out));
        o->focus_hwnd = focus;
        o->behavior = flags;
        int dxt1_ok = host_supports_format(dev, D3DFMT_DXT1, 0, D3DRTYPE_TEXTURE);
        int dxt5_ok = host_supports_format(dev, D3DFMT_DXT5, 0, D3DRTYPE_TEXTURE);
        RE5_INFO("d3d9", "suporte DXT nativo no host: DXT1 %s, DXT5 %s (fallback CPU %s)",
                 dxt1_ok ? "sim" : "não", dxt5_ok ? "sim" : "não",
                 (!dxt1_ok || !dxt5_ok || force_cpu_dxt()) ? "ativo" : "inativo");
    }
    c->eax = (uint32_t)hr;
}

/* ---- IDirect3DDevice9 ---- */

/* RE5_D3D9_CENSUS=1 (etapa V1 do docs/PROJETO_VULKAN_NATIVO.md): o que o RE5 usa da API.
 * Uma linha na primeira vez de cada combinação (tipo de recurso, formato, uso, pool) e de
 * cada versão de shader; com RE5_FPS_LOG, o total a cada 30 s. */
static int census_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("RE5_D3D9_CENSUS") && *getenv("RE5_D3D9_CENSUS") && *getenv("RE5_D3D9_CENSUS") != '0';
    return on;
}

enum { CENSUS_MAX = 256 };
static struct { uint32_t kind, a, b, c; uint32_t n; } g_census[CENSUS_MAX];
static int g_census_n;
static uint32_t g_census_vs, g_census_ps;

static void census_note(uint32_t kind, uint32_t a, uint32_t b, uint32_t c, const char *what)
{
    if (!census_on()) return;
    for (int i = 0; i < g_census_n; i++) {
        if (g_census[i].kind == kind && g_census[i].a == a && g_census[i].b == b && g_census[i].c == c) {
            g_census[i].n++;
            return;
        }
    }
    if (g_census_n < CENSUS_MAX) g_census[g_census_n++] = (typeof(g_census[0])){kind, a, b, c, 1};
    RE5_INFO("censo", "%s", what);
}

static void census_resource(const char *type, uint32_t format, uint32_t usage, uint32_t pool)
{
    if (!census_on()) return;
    char what[160];
    snprintf(what, sizeof what, "%s formato %u (0x%08X) uso 0x%X pool %u", type, format, format, usage, pool);
    census_note((uint32_t)type[0] | (uint32_t)type[1] << 8, format, usage, pool, what);
}

/* Tamanho em DWORDs de um bytecode SM1-3: até o token de fim (0x0000FFFF), pulando os comentários. */
uint32_t re5_d3d9_shader_dwords(const uint32_t *code, uint32_t max)
{
    uint32_t i = 1;
    while (i < max) {
        uint32_t t = code[i];
        if (t == 0x0000FFFFu) return i + 1;
        if ((t & 0xFFFFu) == 0xFFFEu) i += 1 + ((t >> 16) & 0x7FFFu);   /* comentário */
        else i += 1 + ((t >> 24) & 0xFu);                              /* SM2+: tamanho no token */
    }
    return 0;
}

/* RE5_D3D9_SHADER_DUMP=<pasta>: cada shader criado vai para <pasta>/<vs|ps>_<hash>.bin (insumo dos
 * testes do tradutor SM3 -> SPIR-V do backend re5vk). */
static void shader_dump(const DWORD *code, int pixel)
{
    static const char *dir = (const char *)-1;
    if (dir == (const char *)-1) {
        dir = getenv("RE5_D3D9_SHADER_DUMP");
        if (dir && !*dir) dir = NULL;
    }
    if (!dir || !code) return;
    uint32_t n = re5_d3d9_shader_dwords((const uint32_t *)code, 1u << 20);
    if (!n) re5_fatal("d3d9", "shader sem token de fim");
    uint32_t h = 2166136261u;   /* FNV-1a */
    for (uint32_t i = 0; i < n * 4; i++) h = (h ^ ((const uint8_t *)code)[i]) * 16777619u;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s_%08x.bin", dir, pixel ? "ps" : "vs", h);
    FILE *f = fopen(path, "wb");
    if (!f) re5_fatal("d3d9", "RE5_D3D9_SHADER_DUMP: não consegui criar %s", path);
    fwrite(code, 4, n, f);
    fclose(f);
}

static void census_shader(const DWORD *code, int pixel)
{
    shader_dump(code, pixel);
    if (!census_on() || !code) return;
    uint32_t v = (uint32_t)code[0];   /* 0xFFFE0300 = vs_3_0, 0xFFFF0300 = ps_3_0 */
    if (pixel) g_census_ps++;
    else g_census_vs++;
    char what[96];
    snprintf(what, sizeof what, "shader %s_%u_%u (token 0x%08X)", pixel ? "ps" : "vs", (v >> 8) & 0xFF, v & 0xFF, v);
    census_note(pixel ? 'p' : 'v', v, 0, 0, what);
}

static void census_log_totals(void)
{
    if (!census_on()) return;
    RE5_INFO("censo", "até agora: %u vertex shaders, %u pixel shaders, %d combinações distintas", g_census_vs,
             g_census_ps, g_census_n);
}

static void d_CreateVertexShader(CPU *c)
{
    census_shader((const DWORD *)d9_ptr(re5_arg(c, 1)), 0);
    d9a_IDirect3DDevice9_CreateVertexShader(c);
}

static void d_CreatePixelShader(CPU *c)
{
    census_shader((const DWORD *)d9_ptr(re5_arg(c, 1)), 1);
    d9a_IDirect3DDevice9_CreatePixelShader(c);
}

static void d_CreateTexture(CPU *c)
{
    IDirect3DDevice9 *dev = d9_self(c, D9K_DEVICE);
    uint32_t w = re5_arg(c, 1), h = re5_arg(c, 2), levels = re5_arg(c, 3), usage = re5_arg(c, 4);
    D3DFORMAT format = (D3DFORMAT)re5_arg(c, 5);
    D3DPOOL pool = (D3DPOOL)re5_arg(c, 6);
    uint32_t out = re5_arg(c, 7);
    d9_no_shared(re5_arg(c, 8), "IDirect3DDevice9::CreateTexture");
    census_resource("textura", (uint32_t)format, usage, (uint32_t)pool);
    if (!out) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DFORMAT host_format = format;
    int need_dxt_fallback = 0;
    if (is_dxt(format) && !(usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))) {
        if (force_cpu_dxt() || !host_supports_format(dev, format, usage, D3DRTYPE_TEXTURE)) {
            host_format = get_dxt_fallback_format(dev, usage, D3DRTYPE_TEXTURE, format == D3DFMT_DXT1);
            need_dxt_fallback = 1;
        }
    }
    IDirect3DTexture9 *tex = NULL;
    HRESULT hr = dev->lpVtbl->CreateTexture(dev, w, h, levels, usage, host_format, pool, &tex, NULL);
    if (SUCCEEDED(hr) && tex) {
        uint32_t g = d9_wrap(tex, D9K_TEXTURE);
        if (need_dxt_fallback) {
            d9_obj *o = obj_of(g);
            uint32_t actual_levels = tex->lpVtbl->GetLevelCount(tex);
            o->dxt_storage.orig_format = (uint32_t)format;
            o->dxt_storage.fallback_fmt = (uint32_t)host_format;
            o->dxt_storage.width = w;
            o->dxt_storage.height = h;
            o->dxt_storage.levels = actual_levels;
            o->dxt_storage.faces = 1;
            o->dxt_storage.levels_data = calloc(actual_levels, sizeof(uint8_t *));
            o->dxt_storage.levels_size = calloc(actual_levels, sizeof(uint32_t));
            o->dxt = &o->dxt_storage;
            RE5_DEBUG("d3d9", "CreateTexture %ux%u DXT%d (%u níveis) -> fallback host %u",
                      w, h, dxt_mode(format), actual_levels, (unsigned)host_format);
        }
        wr32(out, g);
    } else {
        wr32(out, 0);
    }
    c->eax = (uint32_t)hr;
}

static void d_CreateCubeTexture(CPU *c)
{
    IDirect3DDevice9 *dev = d9_self(c, D9K_DEVICE);
    uint32_t edge = re5_arg(c, 1), levels = re5_arg(c, 2), usage = re5_arg(c, 3);
    D3DFORMAT format = (D3DFORMAT)re5_arg(c, 4);
    D3DPOOL pool = (D3DPOOL)re5_arg(c, 5);
    uint32_t out = re5_arg(c, 6);
    d9_no_shared(re5_arg(c, 7), "IDirect3DDevice9::CreateCubeTexture");
    census_resource("cubo", (uint32_t)format, usage, (uint32_t)pool);
    if (!out) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DFORMAT host_format = format;
    int need_dxt_fallback = 0;
    if (is_dxt(format) && !(usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))) {
        if (force_cpu_dxt() || !host_supports_format(dev, format, usage, D3DRTYPE_CUBETEXTURE)) {
            host_format = get_dxt_fallback_format(dev, usage, D3DRTYPE_CUBETEXTURE, format == D3DFMT_DXT1);
            need_dxt_fallback = 1;
        }
    }
    IDirect3DCubeTexture9 *cube = NULL;
    HRESULT hr = dev->lpVtbl->CreateCubeTexture(dev, edge, levels, usage, host_format, pool, &cube, NULL);
    if (SUCCEEDED(hr) && cube) {
        uint32_t g = d9_wrap(cube, D9K_CUBETEXTURE);
        if (need_dxt_fallback) {
            d9_obj *o = obj_of(g);
            uint32_t actual_levels = cube->lpVtbl->GetLevelCount(cube);
            o->dxt_storage.orig_format = (uint32_t)format;
            o->dxt_storage.fallback_fmt = (uint32_t)host_format;
            o->dxt_storage.width = edge;
            o->dxt_storage.height = edge;
            o->dxt_storage.levels = actual_levels;
            o->dxt_storage.faces = 6;
            o->dxt_storage.levels_data = calloc(actual_levels * 6u, sizeof(uint8_t *));
            o->dxt_storage.levels_size = calloc(actual_levels * 6u, sizeof(uint32_t));
            o->dxt = &o->dxt_storage;
            RE5_DEBUG("d3d9", "CreateCubeTexture edge %u DXT%d (%u níveis x 6 faces) -> fallback host %u",
                      edge, dxt_mode(format), actual_levels, (unsigned)host_format);
        }
        wr32(out, g);
    } else {
        wr32(out, 0);
    }
    c->eax = (uint32_t)hr;
}

static void d_GetCreationParameters(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_DEVICE);
    IDirect3DDevice9 *dev = (IDirect3DDevice9 *)o->host;
    uint32_t out = re5_arg(c, 1);
    if (!out) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DDEVICE_CREATION_PARAMETERS p;
    HRESULT hr = dev->lpVtbl->GetCreationParameters(dev, &p);
    if (SUCCEEDED(hr)) {   /* UINT, D3DDEVTYPE, HWND (32 bits no guest), DWORD */
        wr32(out, p.AdapterOrdinal);
        wr32(out + 4, (uint32_t)p.DeviceType);
        wr32(out + 8, o->focus_hwnd);
        wr32(out + 12, o->behavior);
    }
    c->eax = (uint32_t)hr;
}

static void d_Reset(CPU *c)
{
    IDirect3DDevice9 *dev = d9_self(c, D9K_DEVICE);
    uint32_t ppva = re5_arg(c, 1);
    if (!ppva) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DPRESENT_PARAMETERS pp;
    pp_from_guest_or_die(ppva, &pp, "IDirect3DDevice9::Reset");
    re5_touch_ui_device_release(dev);   /* o bloco de estado do toque nativo não pode sobreviver ao Reset */
    HRESULT hr = dev->lpVtbl->Reset(dev, &pp);
    re5_d3d9_pp_to_guest(&pp, ppva);
    /* Tela cheia do guest = janela sem bordas do tamanho do monitor no host. */
    d9_obj *o = self_obj(c, D9K_DEVICE);
    uint32_t target_hwnd = rd32(ppva + PP_HWND) ? rd32(ppva + PP_HWND) : (o ? o->focus_hwnd : 0);
    if (SUCCEEDED(hr) && force_windowed() && target_hwnd) {
        re5_user32_set_fullscreen(target_hwnd, !rd32(ppva + 32), pp.BackBufferWidth, pp.BackBufferHeight);
    }
    RE5_INFO("d3d9", "Reset: %ux%u formato %u, %s, intervalo 0x%X (%s) -> 0x%08X", pp.BackBufferWidth,
             pp.BackBufferHeight, (unsigned)pp.BackBufferFormat,
             rd32(ppva + 32) ? "janela" : force_windowed() ? "tela cheia (no host: janela)" : "tela cheia",
             pp.PresentationInterval, pp.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE ? "sem vsync" : "vsync",
             (uint32_t)hr);
    c->eax = (uint32_t)hr;
}

/* RE5_FPS_LOG=1: uma linha por segundo com os Present daquele segundo (medir
 * o benchmark sem o perfil, que custa desempenho). */
static uint64_t g_buf_n[2], g_buf_bytes[2], g_buf_ns[2], g_buf_max[2];
static uint64_t g_q_calls, g_q_false;   /* Query::GetData: chamadas e S_FALSE (ver q_GetData) */

static void fps_log(void)
{
    static int on = -1;
    static uint32_t t0, n0;
    static uint64_t th0, d30, dr0, hp0, lw0, dp0, dn0, pn0, qc0, qf0;
    if (on < 0) {
        on = getenv("RE5_FPS_LOG") && *getenv("RE5_FPS_LOG") && *getenv("RE5_FPS_LOG") != '0';
        re5_stats_on = on;
    }
    if (!on) return;
    uint32_t now = SDL_GetTicks();
    if (!t0) { t0 = now; n0 = g_presents; return; }
    if (now - t0 >= 1000u) {
        double dt = (double)(now - t0);
        uint64_t th = re5_stat_total(RE5_ST_THUNKS), d3 = re5_stat_total(RE5_ST_D3D9),
                 dr = re5_stat_total(RE5_ST_DRAWS), hp = re5_stat_total(RE5_ST_HEAP),
                 lw = re5_stat_total(RE5_ST_LOCKWAIT_NS), dp = re5_stat_dispatches(),
                 dn = re5_stat_total(RE5_ST_D3D9_NS), pn = re5_stat_total(RE5_ST_PRESENT_NS);
        /* Por segundo: thunks do HLE (e, deles, D3D9 e Draw*), Heap*, dispatches
         * (call/jmp indiretos), a espera no lock em ms somados das threads, e os ms
         * dentro do Direct3D do host (d3d9_ms: ponte + front-end da DXVK na thread
         * do jogo; present_ms: o Present, onde a DXVK espera a GPU). */
        RE5_INFO("d3d9",
                 "fps %.1f (Present %u) thunks %llu d3d9 %llu draws %llu heap %llu dispatch %llu lock_ms %.1f "
                 "d3d9_ms %.1f present_ms %.1f query %llu query_false %llu",
                 (double)(g_presents - n0) * 1000.0 / dt, g_presents,
                 (unsigned long long)((th - th0) * 1000.0 / dt), (unsigned long long)((d3 - d30) * 1000.0 / dt),
                 (unsigned long long)((dr - dr0) * 1000.0 / dt), (unsigned long long)((hp - hp0) * 1000.0 / dt),
                 (unsigned long long)(dp > dp0 ? (dp - dp0) * 1000.0 / dt : 0),
                 (double)(lw - lw0) / 1e6 * 1000.0 / dt, (double)(dn - dn0) / 1e6 * 1000.0 / dt,
                 (double)(pn - pn0) / 1e6 * 1000.0 / dt,
                 (unsigned long long)((g_q_calls - qc0) * 1000.0 / dt),
                 (unsigned long long)((g_q_false - qf0) * 1000.0 / dt));
        qc0 = g_q_calls;
        qf0 = g_q_false;
        th0 = th; d30 = d3; dr0 = dr; hp0 = hp; lw0 = lw; dp0 = dp; dn0 = dn; pn0 = pn;
        static int tick, cpu_tick;
        if (++cpu_tick % 30 == 0) {   /* CPU por thread a cada 30 s */
            re5_log_process_cpu();
            census_log_totals();
        }
        if (++tick % 10 == 0) re5_thunk_log_top(10, dt / 1000.0 * 10);   /* a cada 10 s, média desse intervalo */
        t0 = now;
        n0 = g_presents;
    }
}

/* RE5_D3D9_SHOT=300,600: o back buffer desses Present (contados a partir de 1)
 * vai para <RE5_D3D9_SHOT_DIR ou .>/frame_<N>.bmp, antes de ser apresentado.
 * Evidência de quadro e base para comparar quadros sem olhar a tela. */
static int shot_wanted(uint32_t n)
{
    const char *e = getenv("RE5_D3D9_SHOT");
    for (const char *p = e; p && *p;) {
        char *end;
        unsigned long v = strtoul(p, &end, 10);
        if (end == p) break;
        if (v == n) return 1;
        p = *end == ',' ? end + 1 : end;
    }
    return 0;
}

static void put_le(uint8_t *p, uint32_t v, int n)
{
    for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static void shot(IDirect3DDevice9 *dev, uint32_t n)
{
    IDirect3DSurface9 *bb = NULL, *sys = NULL;
    D3DSURFACE_DESC d;
    D3DLOCKED_RECT lr;
    const char *dir = getenv("RE5_D3D9_SHOT_DIR");
    char path[1024];
    snprintf(path, sizeof path, "%s/frame_%u.bmp", dir && *dir ? dir : ".", n);
    HRESULT hr = dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    if (SUCCEEDED(hr)) hr = bb->lpVtbl->GetDesc(bb, &d);
    if (SUCCEEDED(hr) && d.Format != D3DFMT_X8R8G8B8 && d.Format != D3DFMT_A8R8G8B8) hr = E_FAIL;
    if (SUCCEEDED(hr))
        hr = dev->lpVtbl->CreateOffscreenPlainSurface(dev, d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, NULL);
    if (SUCCEEDED(hr)) hr = dev->lpVtbl->GetRenderTargetData(dev, bb, sys);
    if (SUCCEEDED(hr)) hr = sys->lpVtbl->LockRect(sys, &lr, NULL, D3DLOCK_READONLY);
    FILE *f = SUCCEEDED(hr) ? fopen(path, "wb") : NULL;
    if (f) {   /* BMP de 32 bits de cima para baixo (altura negativa) */
        uint8_t h[54] = {'B', 'M'};
        uint32_t row = d.Width * 4u;
        put_le(h + 2, 54u + row * d.Height, 4);
        put_le(h + 10, 54, 4);
        put_le(h + 14, 40, 4);
        put_le(h + 18, d.Width, 4);
        put_le(h + 22, (uint32_t)-(int32_t)d.Height, 4);
        put_le(h + 26, 1, 2);
        put_le(h + 28, 32, 2);
        fwrite(h, 1, sizeof h, f);
        for (uint32_t y = 0; y < d.Height; y++) fwrite((const uint8_t *)lr.pBits + (size_t)y * lr.Pitch, 1, row, f);
        fclose(f);
        RE5_INFO("d3d9", "Present %u: back buffer %ux%u em %s", n, d.Width, d.Height, path);
    } else {
        RE5_WARN("d3d9", "Present %u: captura do back buffer falhou (0x%08X)", n, (uint32_t)hr);
    }
    if (sys && SUCCEEDED(hr)) sys->lpVtbl->UnlockRect(sys);
    if (sys) sys->lpVtbl->Release(sys);
    if (bb) bb->lpVtbl->Release(bb);
}

/* O guest manda as constantes de vertex shader; a sobreposição de colisão (coldebug) procura nelas a
 * matriz de câmera. Fora isso, é o repasse automático de sempre. */
static void d_SetVertexShaderConstantF(CPU *c)
{
    re5_perf_note_render();   /* a thread de render, para a afinidade/ADPF */
    IDirect3DDevice9 *dev = d9_self(c, D9K_DEVICE);
    uint32_t start = re5_arg(c, 1), n = re5_arg(c, 3);
    const float *data = d9_ptr(re5_arg(c, 2));
    re5_coldebug_vs_const(start, data, n);
    c->eax = (uint32_t)dev->lpVtbl->SetVertexShaderConstantF(dev, start, data, n);
}

uint64_t re5_frame_cap_next(uint64_t now, uint64_t prev, uint64_t period)
{
    if (!prev || now > prev + period) return now + period;
    return prev + period;
}

/* Espera o prazo do quadro (RE5_FPS_CAP), com o lock do guest solto: dorme até ~1 ms antes e
 * cede a CPU no resto. Bateria e calor no celular; o jogo segue em tempo variável. */
/* Devolve quanto dormiu (ns), para o ADPF não contar a espera como trabalho. */
static uint64_t frame_cap(void)
{
    static int64_t period = -1, coop_period = -1;
    static uint64_t deadline;
    if (period < 0) {
        const char *e = getenv("RE5_FPS_CAP");
        long fps = e ? strtol(e, NULL, 10) : 0;
        period = fps > 0 && fps <= 1000 ? (int64_t)(1000000000LL / fps) : 0;
        if (period) RE5_INFO("d3d9", "limite de FPS: %ld (RE5_FPS_CAP)", fps);
        /* Co-op: cada quadro manda pacotes ao parceiro. Sem teto o PC passa de 600 fps, inunda o Wi-Fi e o
         * celular le estados com segundos de atraso (personagem desliza e teleporta). RE5_COOP_FPS=0 desliga. */
        const char *c = getenv("RE5_COOP_FPS");
        long cf = c && *c ? strtol(c, NULL, 10) : 60;
        coop_period = cf > 0 && cf <= 1000 ? (int64_t)(1000000000LL / cf) : 0;
    }
    int64_t period_now = period;
    if (coop_period && steam_lan_coop_active() && (!period || coop_period > period)) period_now = coop_period;
    if (!period_now) return 0;
    uint64_t start = re5_stat_now_ns();
    deadline = re5_frame_cap_next(start, deadline, (uint64_t)period_now);
    for (;;) {
        uint64_t now = re5_stat_now_ns();
        if (now >= deadline) break;
        uint64_t left = deadline - now;
        if (left > 2000000u) SDL_Delay((Uint32)((left - 1000000u) / 1000000u));
        else SDL_Delay(0);
    }
    return re5_stat_now_ns() - start;
}

/* ---- consultas de evento ----
 * O RE5 usa D3DQUERYTYPE_EVENT para esperar a GPU entre quadros. No celular isso deixa a GPU parada
 * enquanto a CPU monta o quadro seguinte; com ~75% de uso o governador da GPU móvel (Mali/Adreno)
 * não sobe de clock e a CPU espera em D3DGETDATA_FLUSH em todo quadro.
 * RE5_FPS_LOG conta as chamadas de GetData e quantas devolveram S_FALSE ("ainda não").
 * RE5_QUERY_LAG=<n> (padrão 3 no Android, 0 no PC): evento emitido há n ou mais Present conta como
 * pronto ANTES de chamar o backend (evita lock/flush por D3DGETDATA_FLUSH); quem limita os quadros em
 * voo passa a ser o RE5VK_LATENCY / swapchain da DXVK.
 * Desligado no Android em 11/11 (suspeita de lixo por Lock(NOOVERWRITE) sobre dados que a GPU ainda
 * lê): o lixo continuou igual e o fps do re5vk caiu muito, com uma thread a 99% (o jogo gira no
 * GetData até a GPU acabar o quadro; no re5vk cada volta pega o mutex e consulta as fences). Voltou. */

static int query_lag(void)
{
    static int lag = -1;
    if (lag < 0) {
        const char *e = getenv("RE5_QUERY_LAG");
#if defined(__ANDROID__)
        lag = e ? atoi(e) : 3;
#else
        lag = e ? atoi(e) : 0;
#endif
        if (lag < 0) lag = 0;
        if (lag) RE5_INFO("d3d9", "RE5_QUERY_LAG=%d: consulta de evento pronta %d Present depois do Issue", lag, lag);
    }
    return lag;
}

static void q_Issue(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_QUERY);
    IDirect3DQuery9 *q = (IDirect3DQuery9 *)o->host;
    DWORD flags = re5_arg(c, 1);
    if (flags & D3DISSUE_END) o->q_issued = g_presents + 1;
    c->eax = (uint32_t)q->lpVtbl->Issue(q, flags);
}

static void q_GetData(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_QUERY);
    IDirect3DQuery9 *q = (IDirect3DQuery9 *)o->host;
    void *data = d9_ptr(re5_arg(c, 1));
    DWORD size = re5_arg(c, 2), flags = re5_arg(c, 3);
    __atomic_fetch_add(&g_q_calls, 1, __ATOMIC_RELAXED);
    int lag = query_lag();
    if (lag && o->q_issued && g_presents + 1u - o->q_issued >= (uint32_t)lag) {
        if (!o->q_event_cached)
            o->q_event_cached = (q->lpVtbl->GetType(q) == D3DQUERYTYPE_EVENT) ? 1 : -1;
        if (o->q_event_cached > 0) {
            if (data && size >= sizeof(BOOL)) *(BOOL *)data = TRUE;
            c->eax = (uint32_t)D3D_OK;
            return;
        }
    }
    HRESULT hr = q->lpVtbl->GetData(q, data, size, flags);
    if (hr == S_FALSE) __atomic_fetch_add(&g_q_false, 1, __ATOMIC_RELAXED);
    c->eax = (uint32_t)hr;
}

/* Limitador de quadro do PRÓPRIO jogo. O objeto de tempo (ponteiro global em 0x012340A4) guarda
 * em +0x3C o teto de fps como float, gravado uma vez em 0x00425F76 a partir da constante 120.0f
 * (0x010BCDDC, compartilhada com dezenas de outros usos: não dá para trocar a constante). O laço de
 * 0x00427039 espera até (1000 / teto) ms por quadro, daí o limite de 120 fps mesmo sem vsync
 * (config.ini com VSYNC=OFF e FrameRate=VARIABLE). Mudar o teto não mexe no passo de tempo: o jogo
 * continua medindo o delta pelo relógio, só deixa de dormir/girar esperando.
 * RE5_GAME_FPS_CAP=<fps> escolhe o teto (120 = comportamento original); padrão: sem teto. */
#define RE5_GAME_TIMER_PTR 0x012340A4u
#define RE5_GAME_TIMER_CAP 0x3Cu
static float game_f(uint32_t va) { uint32_t b = rd32(va); float f; memcpy(&f, &b, 4); return f; }
static void game_fps_cap_lift(void)
{
    static float want;
    static int told, laps;
    static re5_game_speed sp;
    uint32_t t = re5_mem_is_mapped(RE5_GAME_TIMER_PTR, 4) ? rd32(RE5_GAME_TIMER_PTR) : 0;
    if (!t || !re5_mem_is_mapped(t + 0x38u, 0x40u)) return;   /* o jogo ainda não criou o objeto */
    if (want == 0.0f) {
        const char *e = getenv("RE5_GAME_FPS_CAP");
        long fps = e && *e ? strtol(e, NULL, 10) : 0;
        want = fps > 0 ? (float)fps : 100000.0f;
    }
    const float cap = game_f(t + RE5_GAME_TIMER_CAP), nw = re5_game_cap_fix(cap, want);
    if (nw != 0.0f) {   /* também depois de o jogador mexer na opção de FPS: o jogo regrava 120 */
        uint32_t b;
        memcpy(&b, &nw, 4);
        wr32(t + RE5_GAME_TIMER_CAP, b);
        if (told++ < 3) RE5_INFO("d3d9", "teto de fps do jogo: %.0f -> %.0f (RE5_GAME_FPS_CAP=<fps>; 120 = original)", cap, nw);
    }
    double r;
    if (re5_game_speed_frame(&sp, re5_stat_now_ns(), game_f(t + 0x38u), game_f(t + 0x68u), game_f(t + 0x74u), 10000000000ull, &r) &&
        (laps++ % 30 == 0 || r > 1.03) && laps < 400)
        RE5_INFO("d3d9", "velocidade do jogo: %.3f do tempo real (teto %.0f fps, escala %.2f)%s", r, cap, game_f(t + 0x74u),
                 r > 1.03 ? " ACELERADO" : "");
}

static void d_Present(CPU *c)
{
    IDirect3DDevice9 *dev = d9_self(c, D9K_DEVICE);
    const RECT *src = d9_ptr(re5_arg(c, 1)), *dst = d9_ptr(re5_arg(c, 2));
    HWND over = host_hwnd(re5_arg(c, 3), "IDirect3DDevice9::Present");
    const RGNDATA *dirty = d9_ptr(re5_arg(c, 4));
    HRESULT hr;
    uint64_t cap_idle = 0, present_ns = 0;
    re5_coldebug_draw(dev);
    re5_lan_menu_draw(dev);
    re5_touch_ui_draw(dev);   /* toque nativo (Android por padrão; PC com RE5_TOUCH_NATIVE=1) */
    if (shot_wanted(g_presents + 1)) shot(dev, g_presents + 1);
    re5_dump_at_present(g_presents + 1);
    re5_capture_at_present(g_presents + 1);
    re5_det_on_present();
    {
        RE5_BLOCKING_BEGIN();
#if defined(__ANDROID__)
        re5_android_present_enter();   /* segundo plano ou fechando: espera a janela voltar */
#endif
        uint64_t t0 = re5_stat_now_ns();   /* sempre: o ADPF recebe a espera no Present como GPU */
        hr = dev->lpVtbl->Present(dev, src, dst, over, dirty);
        present_ns = re5_stat_now_ns() - t0;
#if defined(__ANDROID__)
        re5_android_present_leave();
#endif
        if (re5_stats_on) {
            uint64_t dt = re5_stat_now_ns() - t0;
            RE5_STAT_ADD(RE5_ST_PRESENT_NS, dt);
            if (re5_thunk_current()) ((re5_thunk *)re5_thunk_current())->ns += dt;
        }
        cap_idle = frame_cap();
        RE5_BLOCKING_END();
    }
    game_fps_cap_lift();
    re5_perf_note_present(cap_idle, present_ns);   /* Android: núcleos grandes + ADPF (fase A2) */
    if (++g_presents == 1) RE5_INFO("d3d9", "primeiro Present -> 0x%08X", (uint32_t)hr);
    else if (g_presents == 100u || g_presents == 1000u || g_presents == 10000u || g_presents % 100000u == 0)
        RE5_INFO("d3d9", "%u Present (último -> 0x%08X)", g_presents, (uint32_t)hr);
    re5_user32_script_tick(g_presents);
    fps_log();
    c->eax = (uint32_t)hr;
}

/* ---- SetPrivateData (recursos e volumes): o host copia o dado ----
 * O IDirect3DVolume9 não herda de IDirect3DResource9, mas o SetPrivateData
 * está no mesmo slot (4) com a mesma assinatura. */

static void r_SetPrivateData(CPU *c)
{
    IDirect3DResource9 *r = (IDirect3DResource9 *)any_obj(c)->host;
    uint32_t flags = re5_arg(c, 4);
    if (flags & D3DSPD_IUNKNOWN) re5_fatal("d3d9", "SetPrivateData com D3DSPD_IUNKNOWN sem implementação");
    c->eax = (uint32_t)r->lpVtbl->SetPrivateData(r, (REFGUID)d9_ptr(re5_arg(c, 1)), d9_ptr(re5_arg(c, 2)),
                                                 re5_arg(c, 3), flags);
}

/* ---- travas ---- */

static d9_lock *lock_push(d9_obj *o)
{
    if (o->nlocks == o->caplocks) {
        uint32_t cap = o->caplocks ? o->caplocks * 2 : 4;
        d9_lock *n = realloc(o->locks, cap * sizeof *n);
        if (!n) re5_fatal("d3d9", "sem memória");
        o->locks = n;
        o->caplocks = cap;
    }
    d9_lock *l = &o->locks[o->nlocks++];
    memset(l, 0, sizeof *l);
    return l;
}

static int lock_find(const d9_obj *o, uint32_t sub)
{
    for (uint32_t i = o->nlocks; i-- > 0;)
        if (o->locks[i].sub == sub) return (int)i;
    return -1;
}

/* Copia a trava de volta para o host (se o guest podia escrever) e a remove. */
/* RE5_FPS_LOG: a cópia da sombra para o buffer do host no Unlock (VB = 0, IB = 1): chamadas, bytes e tempo.
 * O Unlock do vertex buffer foi o maior item de CPU do D3D9 no perfil de 23/11 (73 por s, ~800 us cada). */


enum { TRACK_NONE, TRACK_MARK, TRACK_PAGES };   /* shadow_mark.h, shadow_pages.h */

/* RE5_UNLOCK_PARTIAL=0: copia a faixa travada inteira no Unlock, como até a 0.2.2. =mark: só o método da marca. */
static int unlock_partial(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RE5_UNLOCK_PARTIAL");
        on = e && *e == '0' ? 0 : e && *e == 'm' ? TRACK_MARK : TRACK_PAGES;
        RE5_INFO("d3d9", "Unlock de buffer: copia %s (RE5_UNLOCK_PARTIAL)", on ? "só o que o jogo escreveu" : "a faixa inteira");
    }
    return on;
}

#define MARK_MIN_SIZE  65536u   /* buffer menor que isto: a cópia inteira já é barata */
#define MARK_DISCARDS  3u       /* DISCARDs seguidos até marcar (enche a sombra uma vez) */
#define MARK_MAX_EXITS 4u       /* o jogo alterna DISCARD e leitura neste buffer: desiste dele */

/* No Lock: decide se a sombra deste buffer fica com a marca. `base` = começo do buffer no host. */
static void mark_on_lock(d9_obj *o, const uint8_t *base, uint32_t flags)
{
    int discard = (flags & D3DLOCK_DISCARD) && !(flags & D3DLOCK_READONLY);
    if (!discard) {
        if (o->marked) {
            if (o->marked == TRACK_PAGES) re5_pages_restore(re5_g2h(o->shadow), base, o->shadow_size);
            else re5_mark_restore(re5_g2h(o->shadow), base, o->shadow_size);
            o->marked = TRACK_NONE;
            o->unmarks++;
        }
        o->discards = 0;
        return;
    }
    if (o->marked && o->heavy >= 8 && !o->nlocks) {   /* escreve quase tudo: rastrear custa mais que copiar */
        o->marked = TRACK_NONE;
        o->unmarks = MARK_MAX_EXITS;
        RE5_INFO("d3d9", "%s de %u KB: o jogo escreve mais de 1/%u por trava, cópia inteira", kind_name(o->kind),
                 o->shadow_size >> 10, RE5_PAGES_HEAVY);
    }
    if (o->marked || o->shadow_size < MARK_MIN_SIZE || o->unmarks >= MARK_MAX_EXITS || !unlock_partial()) return;
    if (o->discards < MARK_DISCARDS) o->discards++;
    if (o->discards < MARK_DISCARDS || o->nlocks) return;   /* com outra trava aberta, encher apagaria o que ela escreveu */
    if (unlock_partial() == TRACK_PAGES && re5_pages_begin(re5_g2h(o->shadow), o->shadow_size)) {
        o->marked = TRACK_PAGES;
    } else {
        re5_mark_fill(re5_g2h(o->shadow), 0, o->shadow_size);
        o->marked = TRACK_MARK;
    }
    static int told;
    if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED))
        RE5_INFO("d3d9", "Unlock parcial: rastreio por %s", o->marked == TRACK_PAGES ? "páginas (pagemap)" : "marca na sombra");
}

/* Quanto do que foi travado chegou a ser copiado: uma linha no log aos 2000 Unlock, para conferir no aparelho. */
static void mark_report(uint64_t locked, uint64_t copied)
{
    static uint64_t tl, tc;
    static uint32_t n;
    uint64_t l = __atomic_add_fetch(&tl, locked, __ATOMIC_RELAXED), c = __atomic_add_fetch(&tc, copied, __ATOMIC_RELAXED);
    uint32_t k = __atomic_add_fetch(&n, 1, __ATOMIC_RELAXED);
    if (k == 2000u || k == 20000u)
        RE5_INFO("d3d9", "Unlock parcial: %u travas, %llu MB travados, %llu MB copiados (%.1f%%)", k,
                 (unsigned long long)(l >> 20), (unsigned long long)(c >> 20), l ? (double)c * 100.0 / (double)l : 0.0);
}

static void lock_finish(d9_obj *o, int idx)
{
    d9_lock l = o->locks[idx];   /* a trava sai da lista antes da cópia, que roda sem o lock */
    o->locks[idx] = o->locks[--o->nlocks];
    if (!(l.flags & D3DLOCK_READONLY) && !l.direct) {
        /* Sem o lock do HLE: a cópia de um buffer dinâmico de MBs com ele na mão
         * era 22% das esperas das outras threads no carregamento (RE5_PROFILE).
         * O recurso continua travado no host até o Unlock de quem chamou. */
        RE5_BLOCKING_BEGIN();
        if (l.dxt_orig_format) {
            /* 1) Atualiza a sombra DXT */
            if (o->dxt && o->dxt->levels_data && l.dxt_shadow_idx < o->dxt->faces * o->dxt->levels &&
                o->dxt->levels_data[l.dxt_shadow_idx]) {
                uint32_t level = l.sub % 32u;
                uint32_t mip_w = o->dxt->width >> level; if (!mip_w) mip_w = 1;
                uint32_t full_bw = (mip_w + 3) / 4;
                uint32_t b_size = (l.dxt_orig_format == D3DFMT_DXT1) ? 8 : 16;
                uint32_t full_pitch = full_bw * b_size;
                uint32_t shadow_off = (l.dxt_region_top / 4) * full_pitch + (l.dxt_region_left / 4) * b_size;
                for (uint32_t r = 0; r < l.dxt_guest_rows; r++)
                    memcpy(o->dxt->levels_data[l.dxt_shadow_idx] + shadow_off + (size_t)r * full_pitch,
                           (const uint8_t *)re5_g2h(l.guest) + (size_t)r * l.dxt_guest_pitch,
                           l.dxt_guest_pitch);
            }
            /* 2) Descompacta DXT para os pixels do host (RGBA8, ou A1R5G5B5 para DXT1) */
            if (l.dxt_fallback_fmt == D3DFMT_A1R5G5B5) {
                uint8_t *tmp = malloc((size_t)l.dxt_region_w * l.dxt_region_h * 4);
                if (!tmp) re5_fatal("d3d9", "sem memória");
                re5_dxt1_decode_1555(l.dxt_region_w, l.dxt_region_h, (const uint8_t *)re5_g2h(l.guest),
                                     l.dxt_guest_pitch, l.host, l.pitch, tmp);
                free(tmp);
            } else {
                re5_dxt_decode(dxt_mode((D3DFORMAT)l.dxt_orig_format), l.dxt_region_w, l.dxt_region_h,
                               (const uint8_t *)re5_g2h(l.guest), l.dxt_guest_pitch,
                               l.host, l.pitch, (l.dxt_fallback_fmt == D3DFMT_A8R8G8B8));
            }
        } else {
            const uint8_t *g = re5_g2h(l.guest);
            int is_buf = o->kind == D9K_VERTEXBUFFER || o->kind == D9K_INDEXBUFFER;
            uint64_t b0 = re5_stats_on && is_buf ? re5_stat_now_ns() : 0;
            uint64_t by = (uint64_t)l.row_bytes * l.rows;
            if (is_buf && o->marked) {
                if (o->marked == TRACK_PAGES)
                    by = re5_pages_flush(re5_g2h(o->shadow), o->shadow_size, l.host, l.guest - o->shadow, l.row_bytes);
                else
                    by = re5_mark_flush(re5_g2h(o->shadow), l.host, l.guest - o->shadow, l.row_bytes);
                if (by > l.row_bytes / RE5_PAGES_HEAVY) o->heavy += o->heavy < 255;
                else o->heavy = 0;
                mark_report(l.row_bytes, by);
            } else {
                for (uint32_t z = 0; z < (l.slices ? l.slices : 1); z++) {
                    size_t base = (size_t)z * l.slice_pitch;
                    for (uint32_t r = 0; r < l.rows; r++)
                        re5_copy_big(l.host + base + (size_t)r * l.pitch, g + base + (size_t)r * l.pitch, l.row_bytes);
                }
            }
            if (b0) {
                int k = o->kind == D9K_INDEXBUFFER;
                __atomic_fetch_add(&g_buf_n[k], 1, __ATOMIC_RELAXED);
                __atomic_fetch_add(&g_buf_bytes[k], by, __ATOMIC_RELAXED);
                __atomic_fetch_add(&g_buf_ns[k], re5_stat_now_ns() - b0, __ATOMIC_RELAXED);
                if (by > g_buf_max[k]) g_buf_max[k] = by;
            }
        }
        RE5_BLOCKING_END();
    }
    if (l.owned) k32_heap_free(heap(), l.guest);
}

static void b_Lock(CPU *c)
{
    d9_obj *o = any_obj(c);
    if (o->kind != D9K_VERTEXBUFFER && o->kind != D9K_INDEXBUFFER) not_ours(c, D9K_VERTEXBUFFER, o);
    uint32_t off = re5_arg(c, 1), size = re5_arg(c, 2), pp = re5_arg(c, 3), flags = re5_arg(c, 4);
    if (!pp) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    uint32_t total;
    void *hp = NULL;
    HRESULT hr;
    if (o->kind == D9K_VERTEXBUFFER) {
        IDirect3DVertexBuffer9 *b = (IDirect3DVertexBuffer9 *)o->host;
        D3DVERTEXBUFFER_DESC d;
        b->lpVtbl->GetDesc(b, &d);
        total = d.Size;
        hr = b->lpVtbl->Lock(b, off, size, &hp, flags);
    } else {
        IDirect3DIndexBuffer9 *b = (IDirect3DIndexBuffer9 *)o->host;
        D3DINDEXBUFFER_DESC d;
        b->lpVtbl->GetDesc(b, &d);
        total = d.Size;
        hr = b->lpVtbl->Lock(b, off, size, &hp, flags);
    }
    if (FAILED(hr)) {
        wr32(pp, 0);
        c->eax = (uint32_t)hr;
        return;
    }
    if (!size) size = off < total ? total - off : 0;   /* 0 = até o fim (0, 0 = o buffer inteiro) */
    if (off > total || size > total - off)
        re5_fatal("d3d9", "%s::Lock(%u, %u) fora do buffer de %u bytes, e o host aceitou", kind_name(o->kind), off,
                  re5_arg(c, 2), total);
    /* O backend re5vk guarda os buffers dinâmicos na memória do guest (importada pelo Vulkan): o
     * ponteiro do host já é um endereço do guest, que o jogo recebe direto - sem sombra e sem a
     * cópia no Unlock (19% das esperas da thread principal no perfil de 04/11). */
    uintptr_t hpv = (uintptr_t)hp;
    if (hp && hpv >= re5_guest_base && hpv - re5_guest_base + (uint64_t)size <= 0x100000000ull) {
        d9_lock *l = lock_push(o);
        l->guest = re5_h2g(hp);
        l->host = hp;
        l->pitch = l->row_bytes = size;
        l->rows = 1;
        l->flags = flags;
        l->direct = 1;
        wr32(pp, l->guest);
        c->eax = (uint32_t)hr;
        return;
    }
    if (!o->shadow) {
        o->shadow = k32_heap_alloc(heap(), HEAP_ZERO_MEMORY, total ? total : 1);
        if (!o->shadow) re5_fatal("d3d9", "sem memória do guest para a sombra de um buffer de %u bytes", total);
        o->shadow_size = total;
        /* Primeira trava sem DISCARD: o que o host já tem nessa faixa vale. */
        if (!(flags & D3DLOCK_DISCARD)) memcpy(re5_g2h(o->shadow + off), hp, size);
    }
    if (hp) mark_on_lock(o, (const uint8_t *)hp - off, flags);
    d9_lock *l = lock_push(o);
    l->guest = o->shadow + off;
    l->host = hp;
    l->pitch = l->row_bytes = size;
    l->rows = 1;
    l->flags = flags;
    wr32(pp, l->guest);
    c->eax = (uint32_t)hr;
}

static void b_Unlock(CPU *c)
{
    d9_obj *o = any_obj(c);
    if (o->kind != D9K_VERTEXBUFFER && o->kind != D9K_INDEXBUFFER) not_ours(c, D9K_VERTEXBUFFER, o);
    if (o->nlocks) lock_finish(o, (int)o->nlocks - 1);   /* travas aninhadas: a última aberta */
    if (o->kind == D9K_VERTEXBUFFER) {
        IDirect3DVertexBuffer9 *b = (IDirect3DVertexBuffer9 *)o->host;
        c->eax = (uint32_t)b->lpVtbl->Unlock(b);
    } else {
        IDirect3DIndexBuffer9 *b = (IDirect3DIndexBuffer9 *)o->host;
        c->eax = (uint32_t)b->lpVtbl->Unlock(b);
    }
}

/* Bloco (largura x altura em pixels, bytes) de cada formato que dá para travar. */
static int format_block(D3DFORMAT f, uint32_t *bw, uint32_t *bh, uint32_t *bytes)
{
    *bw = *bh = 1;
    switch ((uint32_t)f) {
    case D3DFMT_A8: case D3DFMT_L8: case D3DFMT_P8: case D3DFMT_R3G3B2: case D3DFMT_A4L4: *bytes = 1; return 0;
    case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_A8R3G3B2:
    case D3DFMT_X4R4G4B4: case D3DFMT_A8P8: case D3DFMT_A8L8: case D3DFMT_V8U8: case D3DFMT_L6V5U5:
    case D3DFMT_D16_LOCKABLE: case D3DFMT_L16: case D3DFMT_R16F:
        *bytes = 2; return 0;
    case D3DFMT_R8G8B8: *bytes = 3; return 0;
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: case D3DFMT_A2B10G10R10: case D3DFMT_A8B8G8R8:
    case D3DFMT_X8B8G8R8: case D3DFMT_G16R16: case D3DFMT_A2R10G10B10: case D3DFMT_X8L8V8U8:
    case D3DFMT_Q8W8V8U8: case D3DFMT_V16U16: case D3DFMT_A2W10V10U10: case D3DFMT_D32F_LOCKABLE:
    case D3DFMT_R32F: case D3DFMT_G16R16F:
        *bytes = 4; return 0;
    case D3DFMT_A16B16G16R16: case D3DFMT_Q16W16V16U16: case D3DFMT_A16B16G16R16F: case D3DFMT_G32R32F:
        *bytes = 8; return 0;
    case D3DFMT_A32B32G32R32F: *bytes = 16; return 0;
    case D3DFMT_DXT1: *bw = *bh = 4; *bytes = 8; return 0;
    case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: *bw = *bh = 4; *bytes = 16; return 0;
    case MAKEFOURCC('A', 'T', 'I', '1'): *bw = *bh = 4; *bytes = 8; return 0;
    case MAKEFOURCC('A', 'T', 'I', '2'): *bw = *bh = 4; *bytes = 16; return 0;
    default: return -1;
    }
}

/* Trava de pixels já aberta no host: bloco no guest com o mesmo pitch, cheio
 * do conteúdo do host (exceto com DISCARD), e D3DLOCKED_RECT do guest. */
static void lock_pixels(d9_obj *o, uint32_t sub, const D3DSURFACE_DESC *desc, const D3DLOCKED_RECT *lr,
                        const RECT *rect, uint32_t flags, uint32_t out)
{
    uint32_t bw, bh, bytes;
    if (format_block(desc->Format, &bw, &bh, &bytes) != 0)
        re5_fatal("d3d9", "%s::LockRect com formato %u sem implementação", kind_name(o->kind), (unsigned)desc->Format);
    uint32_t w = rect ? (uint32_t)(rect->right - rect->left) : desc->Width;
    uint32_t h = rect ? (uint32_t)(rect->bottom - rect->top) : desc->Height;
    uint32_t rows = (h + bh - 1) / bh, row_bytes = (w + bw - 1) / bw * bytes;

    if (o->dxt && o->dxt->orig_format) {
        /* Fallback CPU DXT -> RGBA8 */
        uint32_t face = sub / 32u, level = sub % 32u;
        uint32_t s_idx = face * o->dxt->levels + level;
        uint32_t mip_w = o->dxt->width >> level; if (!mip_w) mip_w = 1;
        uint32_t mip_h = o->dxt->height >> level; if (!mip_h) mip_h = 1;
        uint32_t full_bw = (mip_w + 3) / 4;
        uint32_t full_bh = (mip_h + 3) / 4;
        uint32_t b_size = (o->dxt->orig_format == D3DFMT_DXT1) ? 8 : 16;
        uint32_t full_pitch = full_bw * b_size;
        uint32_t full_size = full_pitch * full_bh;

        if (o->dxt->levels_data && s_idx < o->dxt->faces * o->dxt->levels) {
            if (!o->dxt->levels_data[s_idx]) {
                o->dxt->levels_data[s_idx] = calloc(1, full_size);
                o->dxt->levels_size[s_idx] = full_size;
            }
        }

        uint32_t r_left = rect ? (uint32_t)rect->left : 0;
        uint32_t r_top  = rect ? (uint32_t)rect->top  : 0;
        uint32_t guest_pitch = row_bytes;
        uint64_t guest_size = (uint64_t)guest_pitch * rows;
        if (guest_size > 0x40000000u) re5_fatal("d3d9", "trava DXT de %llu bytes", (unsigned long long)guest_size);
        uint32_t g = k32_heap_alloc(heap(), 0, (uint32_t)guest_size);
        if (!g) re5_fatal("d3d9", "sem memória do guest para travar DXT (%llu bytes)", (unsigned long long)guest_size);

        if (!(flags & D3DLOCK_DISCARD) && o->dxt->levels_data && s_idx < o->dxt->faces * o->dxt->levels &&
            o->dxt->levels_data[s_idx]) {
            uint32_t shadow_off = (r_top / 4) * full_pitch + (r_left / 4) * b_size;
            for (uint32_t r = 0; r < rows; r++)
                memcpy((uint8_t *)re5_g2h(g) + (size_t)r * guest_pitch,
                       o->dxt->levels_data[s_idx] + shadow_off + (size_t)r * full_pitch,
                       guest_pitch);
        }

        d9_lock *l = lock_push(o);
        l->sub = sub;
        l->guest = g;
        l->host = lr->pBits;
        l->pitch = (uint32_t)lr->Pitch;   /* pitch do host para decodificação */
        l->row_bytes = row_bytes;
        l->rows = rows;
        l->flags = flags;
        l->owned = 1;
        l->dxt_orig_format = o->dxt->orig_format;
        l->dxt_fallback_fmt = o->dxt->fallback_fmt;
        l->dxt_region_w = w;
        l->dxt_region_h = h;
        l->dxt_region_left = r_left;
        l->dxt_region_top = r_top;
        l->dxt_guest_pitch = guest_pitch;
        l->dxt_guest_rows = rows;
        l->dxt_shadow_idx = s_idx;

        wr32(out, guest_pitch);
        wr32(out + 4, g);
        return;
    }

    if (lr->Pitch <= 0 || (uint32_t)lr->Pitch < row_bytes || !rows)
        re5_fatal("d3d9", "%s::LockRect: pitch %d do host para %u bytes por linha", kind_name(o->kind), lr->Pitch,
                  row_bytes);
    uint32_t pitch = (uint32_t)lr->Pitch;
    uint64_t size = (uint64_t)pitch * (rows - 1) + row_bytes;
    if (size > 0x40000000u) re5_fatal("d3d9", "trava de %llu bytes", (unsigned long long)size);
    uint32_t g = k32_heap_alloc(heap(), 0, (uint32_t)size);
    if (!g) re5_fatal("d3d9", "sem memória do guest para travar %llu bytes", (unsigned long long)size);
    if (!(flags & D3DLOCK_DISCARD))
        for (uint32_t r = 0; r < rows; r++)
            memcpy((uint8_t *)re5_g2h(g) + (size_t)r * pitch, (const uint8_t *)lr->pBits + (size_t)r * pitch, row_bytes);
    d9_lock *l = lock_push(o);
    l->sub = sub;
    l->guest = g;
    l->host = lr->pBits;
    l->pitch = pitch;
    l->row_bytes = row_bytes;
    l->rows = rows;
    l->flags = flags;
    l->owned = 1;
    wr32(out, pitch);      /* D3DLOCKED_RECT do guest: INT Pitch; void *pBits (32 bits) */
    wr32(out + 4, g);
}

static const RECT *rect_from(uint32_t va, RECT *tmp)
{
    if (!va) return NULL;
    memcpy(tmp, re5_g2h(va), sizeof *tmp);   /* 4 LONGs de 32 bits nos dois lados */
    return tmp;
}

static void t_LockRect(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_TEXTURE);
    IDirect3DTexture9 *t = (IDirect3DTexture9 *)o->host;
    uint32_t level = re5_arg(c, 1), out = re5_arg(c, 2), flags = re5_arg(c, 4);
    RECT tmp;
    const RECT *rect = rect_from(re5_arg(c, 3), &tmp);
    if (!out || lock_find(o, level) >= 0) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DSURFACE_DESC desc;
    D3DLOCKED_RECT lr;
    HRESULT hr = t->lpVtbl->GetLevelDesc(t, level, &desc);
    if (SUCCEEDED(hr)) hr = t->lpVtbl->LockRect(t, level, &lr, rect, flags);
    if (SUCCEEDED(hr)) {
        if (o->dxt && o->dxt->orig_format) desc.Format = (D3DFORMAT)o->dxt->orig_format;
        lock_pixels(o, level, &desc, &lr, rect, flags, out);
    }
    c->eax = (uint32_t)hr;
}

static void t_UnlockRect(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_TEXTURE);
    IDirect3DTexture9 *t = (IDirect3DTexture9 *)o->host;
    uint32_t level = re5_arg(c, 1);
    int i = lock_find(o, level);
    if (i >= 0) lock_finish(o, i);
    c->eax = (uint32_t)t->lpVtbl->UnlockRect(t, level);
}

static void t_GetLevelDesc(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_TEXTURE);
    IDirect3DTexture9 *t = (IDirect3DTexture9 *)o->host;
    uint32_t level = re5_arg(c, 1), pdesc = re5_arg(c, 2);
    if (!pdesc) { c->eax = (uint32_t)D3DERR_INVALIDCALL; return; }
    D3DSURFACE_DESC *d = re5_g2h(pdesc);
    HRESULT hr = t->lpVtbl->GetLevelDesc(t, level, d);
    if (SUCCEEDED(hr) && o->dxt && o->dxt->orig_format) {
        d->Format = (D3DFORMAT)o->dxt->orig_format;
    }
    c->eax = (uint32_t)hr;
}

static void t_GetSurfaceLevel(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_TEXTURE);
    IDirect3DTexture9 *t = (IDirect3DTexture9 *)o->host;
    uint32_t level = re5_arg(c, 1), pp = re5_arg(c, 2);
    if (!pp) { c->eax = (uint32_t)D3DERR_INVALIDCALL; return; }
    IDirect3DSurface9 *surf = NULL;
    HRESULT hr = t->lpVtbl->GetSurfaceLevel(t, level, &surf);
    if (SUCCEEDED(hr) && surf) {
        uint32_t g = d9_wrap(surf, D9K_SURFACE);
        d9_obj *so = obj_of(g);
        if (so && o->dxt && o->dxt->orig_format) {
            so->dxt = o->dxt;
            so->dxt_surface_sub = level;
        }
        wr32(pp, g);
    } else {
        wr32(pp, 0);
    }
    c->eax = (uint32_t)hr;
}

/* Volume: o mesmo que lock_pixels, fatia a fatia (D3DLOCKED_BOX do guest: RowPitch, SlicePitch, pBits). */
static void lock_box(d9_obj *o, uint32_t sub, const D3DVOLUME_DESC *desc, const D3DLOCKED_BOX *lb, const D3DBOX *box,
                     uint32_t flags, uint32_t out)
{
    uint32_t bw, bh, bytes;
    if (format_block(desc->Format, &bw, &bh, &bytes) != 0)
        re5_fatal("d3d9", "%s::LockBox com formato %u sem implementação", kind_name(o->kind), (unsigned)desc->Format);
    uint32_t w = box ? box->Right - box->Left : desc->Width;
    uint32_t h = box ? box->Bottom - box->Top : desc->Height;
    uint32_t d = box ? box->Back - box->Front : desc->Depth;
    uint32_t rows = (h + bh - 1) / bh, row_bytes = (w + bw - 1) / bw * bytes;
    if (lb->RowPitch <= 0 || (uint32_t)lb->RowPitch < row_bytes || !rows || !d ||
        lb->SlicePitch < lb->RowPitch * (int)(rows - 1) + (int)row_bytes)
        re5_fatal("d3d9", "%s::LockBox: pitch %d/%d do host para %u bytes x %u linhas", kind_name(o->kind),
                  lb->RowPitch, lb->SlicePitch, row_bytes, rows);
    uint32_t pitch = (uint32_t)lb->RowPitch, spitch = (uint32_t)lb->SlicePitch;
    uint64_t size = (uint64_t)spitch * (d - 1) + (uint64_t)pitch * (rows - 1) + row_bytes;
    if (size > 0x40000000u) re5_fatal("d3d9", "trava de %llu bytes", (unsigned long long)size);
    uint32_t g = k32_heap_alloc(heap(), 0, (uint32_t)size);
    if (!g) re5_fatal("d3d9", "sem memória do guest para travar %llu bytes", (unsigned long long)size);
    if (!(flags & D3DLOCK_DISCARD))
        for (uint32_t z = 0; z < d; z++)
            for (uint32_t r = 0; r < rows; r++) {
                size_t at = (size_t)z * spitch + (size_t)r * pitch;
                memcpy((uint8_t *)re5_g2h(g) + at, (const uint8_t *)lb->pBits + at, row_bytes);
            }
    d9_lock *l = lock_push(o);
    l->sub = sub;
    l->guest = g;
    l->host = lb->pBits;
    l->pitch = pitch;
    l->row_bytes = row_bytes;
    l->rows = rows;
    l->slices = d;
    l->slice_pitch = spitch;
    l->flags = flags;
    l->owned = 1;
    wr32(out, pitch);
    wr32(out + 4, spitch);
    wr32(out + 8, g);
}

static void v_LockBox(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_VOLUMETEXTURE);
    IDirect3DVolumeTexture9 *t = (IDirect3DVolumeTexture9 *)o->host;
    uint32_t level = re5_arg(c, 1), out = re5_arg(c, 2), pbox = re5_arg(c, 3), flags = re5_arg(c, 4);
    D3DBOX box;
    if (pbox) memcpy(&box, re5_g2h(pbox), sizeof box);   /* 6 UINTs nos dois lados */
    if (!out || lock_find(o, level) >= 0) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DVOLUME_DESC desc;
    D3DLOCKED_BOX lb;
    HRESULT hr = t->lpVtbl->GetLevelDesc(t, level, &desc);
    if (SUCCEEDED(hr)) hr = t->lpVtbl->LockBox(t, level, &lb, pbox ? &box : NULL, flags);
    if (SUCCEEDED(hr)) lock_box(o, level, &desc, &lb, pbox ? &box : NULL, flags, out);
    c->eax = (uint32_t)hr;
}

static void v_UnlockBox(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_VOLUMETEXTURE);
    IDirect3DVolumeTexture9 *t = (IDirect3DVolumeTexture9 *)o->host;
    uint32_t level = re5_arg(c, 1);
    int i = lock_find(o, level);
    if (i >= 0) lock_finish(o, i);
    c->eax = (uint32_t)t->lpVtbl->UnlockBox(t, level);
}

static void x_LockRect(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_CUBETEXTURE);
    IDirect3DCubeTexture9 *t = (IDirect3DCubeTexture9 *)o->host;
    uint32_t face = re5_arg(c, 1), level = re5_arg(c, 2), out = re5_arg(c, 3), flags = re5_arg(c, 5);
    uint32_t sub = level + 32u * face;
    RECT tmp;
    const RECT *rect = rect_from(re5_arg(c, 4), &tmp);
    if (!out || lock_find(o, sub) >= 0) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DSURFACE_DESC desc;
    D3DLOCKED_RECT lr;
    HRESULT hr = t->lpVtbl->GetLevelDesc(t, level, &desc);
    if (SUCCEEDED(hr)) hr = t->lpVtbl->LockRect(t, (D3DCUBEMAP_FACES)face, level, &lr, rect, flags);
    if (SUCCEEDED(hr)) {
        if (o->dxt && o->dxt->orig_format) desc.Format = (D3DFORMAT)o->dxt->orig_format;
        lock_pixels(o, sub, &desc, &lr, rect, flags, out);
    }
    c->eax = (uint32_t)hr;
}

static void x_UnlockRect(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_CUBETEXTURE);
    IDirect3DCubeTexture9 *t = (IDirect3DCubeTexture9 *)o->host;
    uint32_t face = re5_arg(c, 1), level = re5_arg(c, 2);
    int i = lock_find(o, level + 32u * face);
    if (i >= 0) lock_finish(o, i);
    c->eax = (uint32_t)t->lpVtbl->UnlockRect(t, (D3DCUBEMAP_FACES)face, level);
}

static void x_GetLevelDesc(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_CUBETEXTURE);
    IDirect3DCubeTexture9 *t = (IDirect3DCubeTexture9 *)o->host;
    uint32_t level = re5_arg(c, 1), pdesc = re5_arg(c, 2);
    if (!pdesc) { c->eax = (uint32_t)D3DERR_INVALIDCALL; return; }
    D3DSURFACE_DESC *d = re5_g2h(pdesc);
    HRESULT hr = t->lpVtbl->GetLevelDesc(t, level, d);
    if (SUCCEEDED(hr) && o->dxt && o->dxt->orig_format) {
        d->Format = (D3DFORMAT)o->dxt->orig_format;
    }
    c->eax = (uint32_t)hr;
}

static void x_GetCubeMapSurface(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_CUBETEXTURE);
    IDirect3DCubeTexture9 *t = (IDirect3DCubeTexture9 *)o->host;
    uint32_t face = re5_arg(c, 1), level = re5_arg(c, 2), pp = re5_arg(c, 3);
    if (!pp) { c->eax = (uint32_t)D3DERR_INVALIDCALL; return; }
    IDirect3DSurface9 *surf = NULL;
    HRESULT hr = t->lpVtbl->GetCubeMapSurface(t, (D3DCUBEMAP_FACES)face, level, &surf);
    if (SUCCEEDED(hr) && surf) {
        uint32_t g = d9_wrap(surf, D9K_SURFACE);
        d9_obj *so = obj_of(g);
        if (so && o->dxt && o->dxt->orig_format) {
            so->dxt = o->dxt;
            so->dxt_surface_sub = face * 32u + level;
        }
        wr32(pp, g);
    } else {
        wr32(pp, 0);
    }
    c->eax = (uint32_t)hr;
}

static void s_LockRect(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_SURFACE);
    IDirect3DSurface9 *s = (IDirect3DSurface9 *)o->host;
    uint32_t out = re5_arg(c, 1), flags = re5_arg(c, 3);
    uint32_t sub = o->dxt ? o->dxt_surface_sub : 0;
    RECT tmp;
    const RECT *rect = rect_from(re5_arg(c, 2), &tmp);
    if (!out || lock_find(o, sub) >= 0) {
        c->eax = (uint32_t)D3DERR_INVALIDCALL;
        return;
    }
    D3DSURFACE_DESC desc;
    D3DLOCKED_RECT lr;
    HRESULT hr = s->lpVtbl->GetDesc(s, &desc);
    if (SUCCEEDED(hr)) hr = s->lpVtbl->LockRect(s, &lr, rect, flags);
    if (SUCCEEDED(hr)) {
        if (o->dxt && o->dxt->orig_format) desc.Format = (D3DFORMAT)o->dxt->orig_format;
        lock_pixels(o, sub, &desc, &lr, rect, flags, out);
    }
    c->eax = (uint32_t)hr;
}

static void s_UnlockRect(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_SURFACE);
    IDirect3DSurface9 *s = (IDirect3DSurface9 *)o->host;
    uint32_t sub = o->dxt ? o->dxt_surface_sub : 0;
    int i = lock_find(o, sub);
    if (i >= 0) lock_finish(o, i);
    c->eax = (uint32_t)s->lpVtbl->UnlockRect(s);
}

static void s_GetDesc(CPU *c)
{
    d9_obj *o = self_obj(c, D9K_SURFACE);
    IDirect3DSurface9 *s = (IDirect3DSurface9 *)o->host;
    uint32_t pdesc = re5_arg(c, 1);
    if (!pdesc) { c->eax = (uint32_t)D3DERR_INVALIDCALL; return; }
    D3DSURFACE_DESC *d = re5_g2h(pdesc);
    HRESULT hr = s->lpVtbl->GetDesc(s, d);
    if (SUCCEEDED(hr) && o->dxt && o->dxt->orig_format) {
        d->Format = (D3DFORMAT)o->dxt->orig_format;
    }
    c->eax = (uint32_t)hr;
}

/* ---- vtables ---- */

static void unknown_method(CPU *c)
{
    const re5_thunk *t = re5_thunk_current();
    re5_fatal("d3d9", "%s sem implementação (this=0x%08X, retorno 0x%08X)", t ? t->name : "?", re5_arg(c, 0),
              rd32(c->esp));
}

typedef struct {
    d9_kind     kind;
    const char *method;
    re5_host_fn fn;
} d9_manual;

static const d9_manual k_manual[] = {
    {D9K_D3D9, "CreateDevice", d_CreateDevice},
    {D9K_D3D9, "CheckDeviceFormat", d_CheckDeviceFormat},
    {D9K_DEVICE, "GetCreationParameters", d_GetCreationParameters},
    {D9K_DEVICE, "Reset", d_Reset},
    {D9K_DEVICE, "Present", d_Present},
    {D9K_QUERY, "Issue", q_Issue},
    {D9K_QUERY, "GetData", q_GetData},
    {D9K_DEVICE, "SetVertexShaderConstantF", d_SetVertexShaderConstantF},
    {D9K_DEVICE, "CreateTexture", d_CreateTexture},
    {D9K_DEVICE, "CreateVertexShader", d_CreateVertexShader},
    {D9K_DEVICE, "CreatePixelShader", d_CreatePixelShader},
    {D9K_DEVICE, "CreateCubeTexture", d_CreateCubeTexture},
    {D9K_SURFACE, "LockRect", s_LockRect},
    {D9K_SURFACE, "UnlockRect", s_UnlockRect},
    {D9K_SURFACE, "GetDesc", s_GetDesc},
    {D9K_TEXTURE, "LockRect", t_LockRect},
    {D9K_TEXTURE, "UnlockRect", t_UnlockRect},
    {D9K_TEXTURE, "GetLevelDesc", t_GetLevelDesc},
    {D9K_TEXTURE, "GetSurfaceLevel", t_GetSurfaceLevel},
    {D9K_CUBETEXTURE, "LockRect", x_LockRect},
    {D9K_CUBETEXTURE, "UnlockRect", x_UnlockRect},
    {D9K_CUBETEXTURE, "GetLevelDesc", x_GetLevelDesc},
    {D9K_CUBETEXTURE, "GetCubeMapSurface", x_GetCubeMapSurface},
    {D9K_VOLUMETEXTURE, "LockBox", v_LockBox},
    {D9K_VOLUMETEXTURE, "UnlockBox", v_UnlockBox},
    {D9K_VERTEXBUFFER, "Lock", b_Lock},
    {D9K_VERTEXBUFFER, "Unlock", b_Unlock},
    {D9K_INDEXBUFFER, "Lock", b_Lock},
    {D9K_INDEXBUFFER, "Unlock", b_Unlock},
    {D9K_SURFACE, "SetPrivateData", r_SetPrivateData},
    {D9K_VOLUME, "SetPrivateData", r_SetPrivateData},
    {D9K_TEXTURE, "SetPrivateData", r_SetPrivateData},
    {D9K_CUBETEXTURE, "SetPrivateData", r_SetPrivateData},
    {D9K_VOLUMETEXTURE, "SetPrivateData", r_SetPrivateData},
    {D9K_VERTEXBUFFER, "SetPrivateData", r_SetPrivateData},
    {D9K_INDEXBUFFER, "SetPrivateData", r_SetPrivateData},
};

static uint32_t vtable_of(int kind)
{
    if (g_vtables[kind]) return g_vtables[kind];
    const d9_iface *it = NULL;
    for (uint32_t i = 0; i < D9_IFACE_COUNT; i++)
        if ((int)k_d9_ifaces[i].kind == kind) it = &k_d9_ifaces[i];
    if (!it || !it->methods) re5_fatal("d3d9", "tipo %d sem vtable", kind);
    uint32_t vt = k32_heap_alloc(heap(), 0, 4u * it->count);
    if (!vt) re5_fatal("d3d9", "sem memória do guest para a vtable de %s", it->iface);
    for (uint32_t s = 0; s < it->count; s++) {
        const d9_method *m = &it->methods[s];
        re5_host_fn fn = s == 0 ? i_QueryInterface : s == 1 ? i_AddRef : s == 2 ? i_Release : m->fn;
        const char *short_name = strstr(m->name, "::") + 2;
        for (size_t k = 0; k < sizeof k_manual / sizeof k_manual[0]; k++)
            if ((int)k_manual[k].kind == kind && !strcmp(k_manual[k].method, short_name)) fn = k_manual[k].fn;
        wr32(vt + 4u * s, re5_thunk_new(m->name, fn ? fn : unknown_method, m->arg_bytes, NULL));
    }
    /* Um handler escrito à mão com nome que não existe na interface é erro de digitação. */
    for (size_t k = 0; k < sizeof k_manual / sizeof k_manual[0]; k++) {
        if ((int)k_manual[k].kind != kind) continue;
        int found = 0;
        for (uint32_t s = 0; s < it->count && !found; s++)
            found = !strcmp(strstr(it->methods[s].name, "::") + 2, k_manual[k].method);
        if (!found) re5_fatal("d3d9", "handler para %s::%s, que não existe", it->iface, k_manual[k].method);
    }
    RE5_DEBUG("d3d9", "vtable de %s em 0x%08X (%u métodos)", it->iface, vt, it->count);
    return g_vtables[kind] = vt;
}

/* ---- exports do d3d9.dll ---- */

/* "Uma ferramenta de captura (PIX) está ligada?" - não há nenhuma. */
static void d_D3DPERF_GetStatus(CPU *c) { c->eax = 0; }

static const re5_import_def k_defs[] = {
    {"D3DPERF_GetStatus", d_D3DPERF_GetStatus, 0, 0},
    {"Direct3DCreate9", d_Direct3DCreate9, 4, 0},
    {0},
};

const re5_import_module re5_mod_d3d9 = {"d3d9.dll", k_defs};

uint32_t re5_d3d9_get_presents(void)
{
    return g_presents;
}

#if defined(__ANDROID__)
#include <jni.h>
JNIEXPORT jint JNICALL Java_org_libsdl_app_SDLActivity_nativeGetPresents(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return (jint)g_presents;
}
#endif
