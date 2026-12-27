/* test_vk2_framegen.c - geração de quadros, só a lógica pura: PE e shader sintéticos montados aqui, e o ritmo. Nada da Lossless.dll.
 * Com RE5_SPIRV_VAL apontando para o spirv-val, o SPIR-V sai em vk2_fg_teste.spv e passa por ele. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "../../runtime/src/gfx/vk2/vk2_fg_dll.h"
#include "../../runtime/src/gfx/vk2/vk2_fg_dxbc.h"
#include "../../runtime/src/gfx/vk2/vk2_fg_pace.h"

static void p16(uint8_t *b, size_t o, uint32_t v) { b[o] = (uint8_t)v; b[o + 1] = (uint8_t)(v >> 8); }
static void p32(uint8_t *b, size_t o, uint32_t v) { p16(b, o, v); p16(b, o + 2, v >> 16); }

#define PE_SIZE 1024
#define RS 0x200   /* seção .rsrc no arquivo; RVA 0x1000 */
/* PE32+ com um recurso RT_RCDATA de número 255: "DADOS" */
static void make_pe(uint8_t *b)
{
    memset(b, 0, PE_SIZE);
    p16(b, 0, 0x5A4D); p32(b, 0x3C, 0x80); p32(b, 0x80, 0x4550);
    p16(b, 0x86, 1); p16(b, 0x94, 240);              /* 1 seção, cabeçalho opcional */
    p16(b, 0x98, 0x20B); p32(b, 0x98 + 112 + 16, 0x1000);
    const size_t s = 0x98 + 240;
    memcpy(b + s, ".rsrc", 5); p32(b, s + 8, 0x200); p32(b, s + 12, 0x1000); p32(b, s + 16, 0x200); p32(b, s + 20, RS);
    p16(b, RS + 14, 1); p32(b, RS + 16, 10); p32(b, RS + 20, 0x80000018u);          /* tipo */
    p16(b, RS + 0x18 + 14, 1); p32(b, RS + 0x28, 255); p32(b, RS + 0x2C, 0x80000030u);   /* número */
    p16(b, RS + 0x30 + 14, 1); p32(b, RS + 0x40, 1033); p32(b, RS + 0x44, 0x48);     /* língua */
    p32(b, RS + 0x48, 0x1080); p32(b, RS + 0x4C, 5);
    memcpy(b + RS + 0x80, "DADOS", 5);
}

static void test_dll(void)
{
    uint8_t b[PE_SIZE];
    char err[256] = "";
    vk2_fg_dll d;
    size_t n = 0;
    make_pe(b);
    CHECK(vk2_fg_dll_open(&d, b, sizeof b, err, sizeof err) == 0);
    const uint8_t *r = vk2_fg_dll_rcdata(&d, 255, &n);
    CHECK(r && n == 5 && !memcmp(r, "DADOS", 5));
    CHECK(!vk2_fg_dll_rcdata(&d, 256, &n));
    /* arquivo cortado em qualquer ponto: recusa ou não acha, sem ler fora */
    for (size_t k = 0; k < sizeof b; k++) {
        uint8_t *c = malloc(k ? k : 1);
        memcpy(c, b, k);
        if (vk2_fg_dll_open(&d, c, k, err, sizeof err) == 0 && k < RS + 0x85) CHECK(!vk2_fg_dll_rcdata(&d, 255, &n));
        free(c);
    }
    /* tamanho e endereço absurdos */
    p32(b, RS + 0x4C, 0xFFFFFFFFu);
    CHECK(vk2_fg_dll_open(&d, b, sizeof b, err, sizeof err) == 0 && !vk2_fg_dll_rcdata(&d, 255, &n));
    make_pe(b);
    p32(b, RS + 20, 0x80FFFFF0u);
    CHECK(vk2_fg_dll_open(&d, b, sizeof b, err, sizeof err) == 0 && !vk2_fg_dll_rcdata(&d, 255, &n));
    make_pe(b);
    p32(b, 0x98 + 112 + 16, 0);   /* sem recursos */
    CHECK(vk2_fg_dll_open(&d, b, sizeof b, err, sizeof err) != 0 && strstr(err, "recursos"));
    CHECK(vk2_fg_dll_open(&d, (const uint8_t *)"texto qualquer", 14, err, sizeof err) != 0 && strstr(err, "MZ"));
}

/* cb0[1], s0, t0, u0, vThreadID; r0.xy = (id + 0.5) * cb0[0].xy; r0 = sample_l(t0, s0, r0.xy, 0) com min16; if (r0.x != 0) r0 = 1; u0[id] = r0 */
static const uint32_t CODE[] = {
    0x0100086Au,
    0x04000059u, 0x00208E46u, 0, 1,
    0x0300005Au, 0x00106000u, 0,
    0x04001858u, 0x00107000u, 0, 0x5555u,
    0x0400189Cu, 0x0011E000u, 0, 0x5555u,
    0x0200005Fu, 0x00020032u,
    0x02000068u, 1,
    0x0400009Bu, 8, 8, 1,
    0x05000056u, 0x00100032u, 0, 0x00020046u, 0,   /* utof (com um token a mais: corrigido em shex()) */
};

static size_t shex(uint32_t *t)
{
    size_t n = 0;
    t[n++] = 5u << 16 | 0x50;
    t[n++] = 0;
    memcpy(t + n, CODE, sizeof CODE - 5 * 4);
    n += sizeof CODE / 4 - 5;
#define T(...) do { const uint32_t a_[] = {__VA_ARGS__}; memcpy(t + n, a_, sizeof a_); t[n] |= (uint32_t)(sizeof a_ / 4) << 24; n += sizeof a_ / 4; } while (0)
    T(86, 0x00100032u, 0, 0x00020046u);                                                                   /* utof r0.xy, vThreadID.xy */
    T(0, 0x00100032u, 0, 0x00100046u, 0, 0x00004002u, 0x3F000000u, 0x3F000000u, 0, 0);                   /* add r0.xy, r0, 0.5 */
    T(56, 0x00100032u, 0, 0x00100046u, 0, 0x00208046u, 0, 0);                                             /* mul r0.xy, r0, cb0[0] */
    T(72, 0x801000F2u, 0x00004001u, 0, 0x00100046u, 0, 0x00107E46u, 0, 0x00106000u, 0, 0x00004001u, 0);   /* sample_l min16f */
    T(31 | 1u << 18, 0x0010000Au, 0);
    T(54, 0x001000F2u, 0, 0x00004002u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
    T(21);
    T(164, 0x0011E0F2u, 0, 0x00020546u, 0x00100E46u, 0);
    T(62);
#undef T
    t[1] = (uint32_t)n;
    return n;
}

static size_t container(uint8_t *b, const uint32_t *t, size_t n)
{
    memset(b, 0, 36);
    memcpy(b, "DXBC", 4);
    p32(b, 24, (uint32_t)(44 + n * 4));
    p32(b, 28, 1);
    p32(b, 32, 36);
    memcpy(b + 36, "SHEX", 4);
    p32(b, 40, (uint32_t)(n * 4));
    for (size_t i = 0; i < n; i++) p32(b, 44 + i * 4, t[i]);
    return 44 + n * 4;
}

static void test_dxbc(void)
{
    uint32_t t[256], *s = NULL;
    uint8_t b[2048];
    size_t nw = 0;
    char err[256] = "";
    vk2_fg_refl r;
    const size_t n = shex(t), len = container(b, t, n);
    CHECK(vk2_fg_dxbc_reflect(b, len, &r, err, sizeof err) == 0);
    CHECK(r.cb == 1 && r.cb_regs == 1 && r.samp == 1 && r.srv == 1 && r.uav == 1 && r.tg[0] == 8 && r.tg[2] == 1);
    const int ok = vk2_fg_dxbc_to_spirv(b, len, VK2_FG_SPV_RGBA8, 1, 1024, &s, &nw, &r, err, sizeof err) == 0;
    if (!ok) printf("%s\n", err);
    CHECK(ok);
    if (!ok) return;
    CHECK(s[0] == 0x07230203u && s[1] == 0x00010300u);
    int relaxed = 0, writes = 0, samples = 0, merges = 0, bindings = 0;
    size_t i = 5, last = 0;
    while (i < nw && s[i] >> 16) {
        const uint32_t op = s[i] & 0xFFFF;
        if (op == 71 && s[i + 2] == 0) relaxed++;
        if (op == 71 && s[i + 2] == 33) bindings |= 1 << (s[i + 3] / 16);
        writes += op == 99;
        samples += op == 88;
        merges += op == 247;
        last = op;
        i += s[i] >> 16;
    }
    CHECK(i == nw && last == 56);   /* OpFunctionEnd fecha o módulo, sem sobra */
    CHECK(relaxed > 0 && writes == 1 && samples == 1 && merges == 1 && bindings == 15);
    const char *val = getenv("RE5_SPIRV_VAL");
    if (val && *val) {
        FILE *f = fopen("vk2_fg_teste.spv", "wb");
        CHECK(f && fwrite(s, 4, nw, f) == nw);
        if (f) fclose(f);
        char cmd[1024];
        snprintf(cmd, sizeof cmd, "\"\"%s\" --target-env vulkan1.1 vk2_fg_teste.spv\"", val);
        CHECK(system(cmd) == 0);
    }
    free(s);
    CHECK(vk2_fg_dxbc_to_spirv(b, len, VK2_FG_SPV_RGBA8, 0, 1024, &s, &nw, &r, err, sizeof err) == 0);
    relaxed = 0;
    for (i = 5; i < nw && s[i] >> 16; i += s[i] >> 16) relaxed += (s[i] & 0xFFFF) == 71 && s[i + 2] == 0;
    CHECK(relaxed == 0);
    free(s);

    /* grupo de 8x8 num limite de 32 e de 16: o corpo sai 2 e 4 vezes, e o LocalSize encolhe; abaixo do que dá para dividir, recusa */
    for (uint32_t lim = 32, k = 2; lim >= 16; lim /= 2, k *= 2) {
        CHECK(vk2_fg_dxbc_to_spirv(b, len, VK2_FG_SPV_RGBA8, 1, lim, &s, &nw, &r, err, sizeof err) == 0 && r.tg[1] == 8);
        uint32_t w = 0, ly = 0;
        for (i = 5; i < nw && s[i] >> 16; i += s[i] >> 16) {
            w += (s[i] & 0xFFFF) == 99;
            if ((s[i] & 0xFFFF) == 16) ly = s[i + 4];
        }
        CHECK(i == nw && w == k && ly == 8 / k);
        if (val && *val) {
            FILE *f = fopen("vk2_fg_teste.spv", "wb");
            CHECK(f && fwrite(s, 4, nw, f) == nw);
            if (f) fclose(f);
            char cmd[1024];
            snprintf(cmd, sizeof cmd, "\"\"%s\" --target-env vulkan1.1 vk2_fg_teste.spv\"", val);
            CHECK(system(cmd) == 0);
        }
        free(s);
    }
    CHECK(vk2_fg_dxbc_to_spirv(b, len, VK2_FG_SPV_RGBA8, 1, 4, &s, &nw, &r, err, sizeof err) != 0 && strstr(err, "limite"));

    /* falhar alto: instrução desconhecida, índice dinâmico, cortado, outro estágio, lixo */
#define BAD(word)                                                                                                  \
    s = NULL;                                                                                                      \
    CHECK(vk2_fg_dxbc_to_spirv(b, container(b, t, n), VK2_FG_SPV_RGBA8, 1, 1024, &s, &nw, &r, err, sizeof err) != 0 && !s && strstr(err, word))
    shex(t); t[n - 1] = 1u << 24 | 200u; BAD("");
    shex(t); t[n - 1] = 1u << 24 | 58u; BAD("ret");                                 /* nop no lugar do ret */
    shex(t); t[0] = 0x50; BAD("compute");
    shex(t); t[1] = 4000; BAD("cortado");
#undef BAD
    shex(t);
    for (size_t k = 0; k < len; k++) {
        uint8_t *c = malloc(k ? k : 1);
        container(b, t, n);
        memcpy(c, b, k);
        s = NULL;
        CHECK(vk2_fg_dxbc_to_spirv(c, k, VK2_FG_SPV_RGBA8, 1, 1024, &s, &nw, &r, err, sizeof err) != 0);
        free(c);
    }
    srand(1);
    for (int k = 0; k < 20000; k++) {   /* bytes trocados: erro ou módulo, nunca leitura fora */
        container(b, t, n);
        for (int j = 0; j < 3; j++) b[44 + (size_t)rand() % (len - 44)] = (uint8_t)rand();
        s = NULL;
        if (vk2_fg_dxbc_to_spirv(b, len, VK2_FG_SPV_RGBA8, 1, 1024, &s, &nw, &r, err, sizeof err) == 0) free(s);
    }
}

#define MS 1000000ull
static void test_pace(void)
{
    vk2_fg_pace p;
    vk2_fg_pace_reset(&p);
    const uint64_t hz120 = 1000000000ull / 120, hz60 = 1000000000ull / 60;
    uint64_t t = 5 * MS;
    /* 50 fps reais numa tela de 120 Hz: o 3º quadro já ganha um gerado */
    CHECK(vk2_fg_pace_frame(&p, t, hz120, 3) == VK2_FG_NO_HISTORY);
    CHECK(vk2_fg_pace_frame(&p, t += 20 * MS, hz120, 3) == VK2_FG_NO_HISTORY);
    for (int i = 0; i < 50; i++) CHECK(vk2_fg_pace_frame(&p, t += 20 * MS, hz120, 3) == VK2_FG_OK);
    CHECK(vk2_fg_pace_hold(&p) > 9900000 && vk2_fg_pace_hold(&p) < 10100000);
    CHECK(vk2_fg_pace_real_at(t, 10 * MS, 0) == t + 10 * MS && vk2_fg_pace_real_at(t, 10 * MS, 1) == t + 5 * MS);
    /* uma pausa (carga) zera o histórico */
    CHECK(vk2_fg_pace_frame(&p, t += 2000 * MS, hz120, 3) == VK2_FG_NO_HISTORY && p.streak == 1);
    /* 100 fps em 120 Hz: não cabem os dois; volta a gerar ao cair para 50, com histórico novo */
    vk2_fg_why w = VK2_FG_OK;
    for (int i = 0; i < 60; i++) w = vk2_fg_pace_frame(&p, t += 10 * MS, hz120, 3);
    CHECK(w == VK2_FG_TOO_FAST && p.streak == 0);
    int waited = 0;
    while (vk2_fg_pace_frame(&p, t += 20 * MS, hz120, 3) == VK2_FG_TOO_FAST) waited++;
    CHECK(waited < 16 && p.streak == 1);
    CHECK(vk2_fg_pace_frame(&p, t += 20 * MS, hz120, 3) == VK2_FG_NO_HISTORY && vk2_fg_pace_frame(&p, t += 20 * MS, hz120, 3) == VK2_FG_OK);
    /* tela de 60 Hz: 50 fps não têm espaço para o dobro, 30 têm */
    vk2_fg_pace_reset(&p);
    for (int i = 0; i < 60; i++) w = vk2_fg_pace_frame(&p, t += 20 * MS, hz60, 3);
    CHECK(w == VK2_FG_TOO_FAST);
    for (int i = 0; i < 60; i++) w = vk2_fg_pace_frame(&p, t += 33 * MS, hz60, 3);
    CHECK(w == VK2_FG_OK);
    /* 12 fps: não gera */
    for (int i = 0; i < 60; i++) w = vk2_fg_pace_frame(&p, t += 83 * MS, hz60, 3);
    CHECK(w == VK2_FG_TOO_SLOW);
    /* oscilar em volta do limite não liga e desliga a cada quadro */
    vk2_fg_pace_reset(&p);
    int flips = 0;
    vk2_fg_why last = VK2_FG_NO_HISTORY;
    for (int i = 0; i < 400; i++) {
        w = vk2_fg_pace_frame(&p, t += (i & 1 ? 14000000 : 14333333), hz120, 3);
        if (i > 40) flips += (w == VK2_FG_TOO_FAST) != (last == VK2_FG_TOO_FAST);
        last = w;
    }
    CHECK(flips <= 1);

    CHECK(vk2_fg_auto_flow(360) == 0.75f && vk2_fg_auto_flow(720) == 0.375f && vk2_fg_auto_flow(1080) == 0.25f && vk2_fg_auto_flow(200) == 1.0f);
    CHECK(vk2_fg_queue_depth(8, 3) == 2 && vk2_fg_queue_depth(6, 3) == 2 && vk2_fg_queue_depth(4, 3) == 1 && vk2_fg_queue_depth(3, 3) == 0);
    /* a fila nunca segura mais imagens do que a especificação deixa: ao pedir a última já há 2 * (fila - 1) + 1 na mão */
    for (uint32_t m = 1; m < 6; m++)
        for (uint32_t i = m; i < 16; i++) {
            const int q = vk2_fg_queue_depth(i, m);
            CHECK(!q || 2u * (uint32_t)(q - 1) + 1u <= i - m);
        }
}

int main(void)
{
    test_dll();
    test_dxbc();
    test_pace();
    CHECK_DONE();
}
