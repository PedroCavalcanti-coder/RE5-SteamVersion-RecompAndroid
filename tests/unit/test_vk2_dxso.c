/*
 * test_vk_dxso.c - tradutor SM3 -> SPIR-V do backend re5vk (runtime/src/gfx/vk2/vk_dxso.c).
 *
 * Sem argumentos: shaders vs_3_0/ps_3_0 montados à mão, cobrindo as instruções que o RE5 usa;
 * com RE5_SPIRV_VAL=<spirv-val> (o do NDK: shader-tools/<host>/spirv-val), cada SPIR-V gerado
 * passa pelo validador da Khronos.
 *
 * Com uma pasta: traduz cada <vs|ps>_*.bin (despejo do RE5_D3D9_SHADER_DUMP), nas variantes
 * sem e com profundidade/alpha test, e valida como acima. Imprime as falhas; sai 1 se houver.
 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "../../runtime/src/gfx/vk2/vk2_dxso.h"

/* ---- montagem de bytecode ---- */

#define VS3 0xFFFE0300u
#define PS3 0xFFFF0300u
#define END 0x0000FFFFu
#define INS(op, len) ((uint32_t)(op) | ((uint32_t)(len) << 24))
#define INSC(op, len, ctl) (INS(op, len) | ((uint32_t)(ctl) << 16))
#define RT(t) ((((uint32_t)(t) & 7u) << 28) | ((((uint32_t)(t) >> 3) & 3u) << 11))
#define DST(t, n, mask) (0x80000000u | RT(t) | ((uint32_t)(mask) << 16) | (uint32_t)(n))
#define DSTSAT(t, n, mask) (DST(t, n, mask) | (1u << 20))
#define SRC(t, n) (0x80000000u | RT(t) | (0xE4u << 16) | (uint32_t)(n))
#define SRCSW(t, n, sw) (0x80000000u | RT(t) | ((uint32_t)(sw) << 16) | (uint32_t)(n))
#define SRCMOD(t, n, mod) (SRC(t, n) | ((uint32_t)(mod) << 24))
#define DCL(usage, idx) (0x80000000u | (uint32_t)(usage) | ((uint32_t)(idx) << 16))
#define DCLS(tt) (0x80000000u | ((uint32_t)(tt) << 27))
#define XXXX 0x00u
#define WWWW 0xFFu

enum { TEMP = 0, INPUT = 1, CONST = 2, ADDR = 3, OUTPUT = 6, CONSTINT = 7, COLOROUT = 8, SAMPLER = 10,
       CONSTBOOL = 14, LOOP = 15, PRED = 19 };

static const char *g_val;   /* spirv-val */
static int g_fail;

/* mesma regra do tradutor no host (o Android liga por padrão; o ctest roda as duas formas) */
static int nanguard_on(void)
{
    const char *e = getenv("RE5VK2_NANGUARD");
    return e && *e == '1';
}

static int validate(const vk2_shader *s, const char *name)
{
    if (s->nwords < 5 || s->spv[0] != 0x07230203u) {
        printf("%s: SPIR-V sem cabeçalho\n", name);
        return -1;
    }
    if (!g_val) return 0;
    char path[512], cmd[1200];
    const char *tmp = getenv("TEMP") ? getenv("TEMP") : "/tmp";
    snprintf(path, sizeof path, "%s/vk2_dxso_test.spv", tmp);
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fwrite(s->spv, 4, s->nwords, f);
    fclose(f);
    snprintf(cmd, sizeof cmd, "\"\"%s\" --target-env vulkan1.1 \"%s\"\"", g_val, path);
#if !defined(_WIN32)
    snprintf(cmd, sizeof cmd, "'%s' --target-env vulkan1.1 '%s'", g_val, path);
#endif
    int rc = system(cmd);
    if (rc != 0) printf("%s: spirv-val recusou (%d); SPIR-V em %s\n", name, rc, path);
    return rc == 0 ? 0 : -1;
}

static void check_shader(const char *name, const uint32_t *code, size_t n, const vk2_dxso_variant *v)
{
    vk2_shader s;
    char err[256];
    if (vk2_dxso_compile(code, n, v, &s, err, sizeof err) != 0) {
        printf("%s: %s\n", name, err);
        g_fail++;
        return;
    }
    if (validate(&s, name) != 0) g_fail++;
    /* RE5_DXSO_STATS=1: conta instruções que viram ALU (custo da emulação de float e da guarda de NaN) */
    const char *st = getenv("RE5_DXSO_STATS");
    if (st && *st == '1') {
        unsigned alu = 0, sel = 0, cmp = 0, mul = 0, ext = 0;
        for (uint32_t i = 5; i < s.nwords;) {
            uint32_t op = s.spv[i] & 0xFFFF, len = s.spv[i] >> 16;
            if (!len) break;
            if (op == 169) sel++;                                   /* OpSelect */
            else if (op >= 180 && op <= 191) cmp++;                 /* OpFOrd* / OpFUnord* */
            else if (op == 133 || op == 142 || op == 148) mul++;    /* OpFMul, OpVectorTimesScalar, OpDot */
            else if (op == 12) ext++;                               /* OpExtInst (clamp, min, max...) */
            if ((op >= 127 && op <= 156) || op == 166 || op == 167 || op == 169 || (op >= 180 && op <= 191) || op == 12)
                alu++;
            i += len;
        }
        printf("STATS %s alu %u select %u cmp %u mul %u extinst %u\n", name, alu, sel, cmp, mul, ext);
    }
    free(s.spv);
}

/* ---- shaders de teste ---- */

static const uint32_t vs_basic[] = {
    VS3,
    INS(31, 2), DCL(0, 0), DST(INPUT, 0, 0xF),          /* dcl_position v0 */
    INS(31, 2), DCL(5, 0), DST(INPUT, 1, 0xF),          /* dcl_texcoord v1 */
    INS(31, 2), DCL(10, 0), DST(INPUT, 2, 0xF),         /* dcl_color v2 */
    INS(31, 2), DCL(0, 0), DST(OUTPUT, 0, 0xF),         /* dcl_position o0 */
    INS(31, 2), DCL(5, 0), DST(OUTPUT, 1, 0xF),         /* dcl_texcoord o1 */
    INS(31, 2), DCL(10, 0), DST(OUTPUT, 2, 0xF),        /* dcl_color o2 */
    INS(31, 2), DCL(11, 0), DST(OUTPUT, 3, 0x1),        /* dcl_fog o3.x */
    INS(81, 5), DST(CONST, 200, 0xF), 0x3F000000u, 0x3F800000u, 0x40000000u, 0u,   /* def c200 */
    INS(20, 2), DST(OUTPUT, 0, 0xF), SRC(INPUT, 0), SRC(CONST, 0),          /* m4x4 o0, v0, c0 */
    INS(4, 4), DST(TEMP, 0, 0x3), SRC(INPUT, 1), SRC(CONST, 200), SRC(CONST, 4),   /* mad r0.xy */
    INS(46, 2), DST(ADDR, 0, 0x1), SRCSW(INPUT, 2, WWWW),                   /* mova a0.x, v2.w */
    INS(1, 3), DST(TEMP, 1, 0xF), SRC(CONST, 10) | (1u << 13), SRCSW(ADDR, 0, XXXX),   /* mov r1, c[a0.x+10] */
    INS(9, 3), DST(TEMP, 0, 0x4), SRC(TEMP, 1), SRC(CONST, 5),             /* dp4 r0.z */
    INS(7, 2), DST(TEMP, 0, 0x8), SRCSW(TEMP, 0, 0xAA),                    /* rsq r0.w, r0.z */
    INS(1, 2), DST(OUTPUT, 1, 0xF), SRC(TEMP, 0),
    INS(1, 2), DSTSAT(OUTPUT, 2, 0xF), SRC(INPUT, 2),
    INS(1, 2), DST(OUTPUT, 3, 0x1), SRCMOD(INPUT, 0, 1),                   /* mov o3.x, -v0 */
    END,
};

static const uint32_t ps_basic[] = {
    PS3,
    INS(31, 2), DCL(5, 0), DST(INPUT, 0, 0x3),          /* dcl_texcoord v0.xy */
    INS(31, 2), DCL(10, 0), DST(INPUT, 1, 0xF),         /* dcl_color v1 */
    INS(31, 2), DCLS(2), DST(SAMPLER, 0, 0xF),          /* dcl_2d s0 */
    INS(31, 2), DCLS(3), DST(SAMPLER, 1, 0xF),          /* dcl_cube s1 */
    INS(31, 2), DCLS(4), DST(SAMPLER, 2, 0xF),          /* dcl_volume s2 */
    INS(31, 2), DCLS(2), DST(SAMPLER, 3, 0xF),          /* dcl_2d s3 (profundidade na variante) */
    INS(66, 3), DST(TEMP, 0, 0xF), SRC(INPUT, 0), SRC(SAMPLER, 0),          /* texld r0, v0, s0 */
    INSC(66, 3, 1), DST(TEMP, 1, 0xF), SRC(INPUT, 1), SRC(SAMPLER, 0),      /* texldp */
    INSC(66, 3, 2), DST(TEMP, 2, 0xF), SRC(INPUT, 1), SRC(SAMPLER, 1),      /* texldb (cubo) */
    INS(95, 3), DST(TEMP, 3, 0xF), SRC(INPUT, 1), SRC(SAMPLER, 2),          /* texldl (volume) */
    INS(66, 3), DST(TEMP, 4, 0xF), SRC(INPUT, 1), SRC(SAMPLER, 3),          /* texld s3 */
    INS(88, 4), DST(TEMP, 0, 0xF), SRC(TEMP, 0), SRC(TEMP, 1), SRC(TEMP, 2),   /* cmp */
    INS(18, 4), DST(TEMP, 0, 0xF), SRC(CONST, 0), SRC(TEMP, 0), SRC(TEMP, 3),  /* lrp */
    INS(90, 4), DST(TEMP, 5, 0x1), SRC(TEMP, 0), SRC(TEMP, 4), SRC(CONST, 1),  /* dp2add */
    INS(36, 2), DST(TEMP, 6, 0x7), SRC(TEMP, 0),                               /* nrm */
    INS(32, 3), DST(TEMP, 5, 0x2), SRCSW(TEMP, 5, XXXX), SRCSW(CONST, 2, XXXX),   /* pow */
    INS(37, 2), DST(TEMP, 7, 0x3), SRCSW(TEMP, 5, XXXX),                       /* sincos */
    INS(91, 2), DST(TEMP, 8, 0xF), SRC(INPUT, 0),                              /* dsx */
    INS(65, 1), DST(TEMP, 0, 0xF),                                             /* texkill r0 */
    INS(5, 3), DST(COLOROUT, 0, 0xF), SRC(TEMP, 0), SRC(INPUT, 1),
    END,
};

static const uint32_t ps_flow[] = {
    PS3,
    INS(31, 2), DCL(5, 0), DST(INPUT, 0, 0xF),
    INS(48, 5), DST(CONSTINT, 0, 0xF), 4, 0, 1, 0,                         /* defi i0, 4, 0, 1, 0 */
    INS(47, 2), DST(CONSTBOOL, 1, 0xF), 1,                                 /* defb b1, true */
    INS(1, 2), DST(TEMP, 0, 0xF), SRC(INPUT, 0),
    INS(27, 2), SRC(LOOP, 0), SRC(CONSTINT, 0),                            /* loop aL, i0 */
    INS(2, 4), DST(TEMP, 0, 0xF), SRC(TEMP, 0), SRC(CONST, 0) | (1u << 13), SRCSW(LOOP, 0, XXXX),   /* c[aL] */
    INSC(45, 2, 1), SRCSW(TEMP, 0, XXXX), SRCSW(CONST, 9, XXXX),           /* break_gt */
    INS(29, 0),                                                            /* endloop */
    INS(38, 1), SRC(CONSTINT, 1),                                          /* rep i1 (do UBO) */
    INS(40, 1), SRC(CONSTBOOL, 0),                                         /* if b0 (do UBO) */
    INS(5, 3), DST(TEMP, 0, 0xF), SRC(TEMP, 0), SRC(CONST, 2),
    INS(44, 0),                                                            /* break */
    INS(5, 3), DST(TEMP, 0, 0xF), SRC(TEMP, 0), SRC(CONST, 2),             /* código morto depois do break */
    INS(42, 0),                                                            /* else */
    INS(2, 3), DST(TEMP, 0, 0xF), SRC(TEMP, 0), SRC(CONST, 3),
    INS(43, 0),                                                            /* endif */
    INS(39, 0),                                                            /* endrep */
    INSC(41, 2, 4), SRCSW(TEMP, 0, XXXX), SRCSW(CONST, 4, XXXX),           /* ifc_lt */
    INS(40, 1), SRC(CONSTBOOL, 1),                                         /* if b1 (def) */
    INS(19, 2), DST(TEMP, 0, 0xF), SRC(TEMP, 0),                           /* frc */
    INS(43, 0),
    INS(43, 0),
    INSC(94, 3, 3), DST(PRED, 0, 0xF), SRC(TEMP, 0), SRC(CONST, 5),        /* setp_ge p0 */
    INS(1, 3) | (1u << 28), DST(TEMP, 0, 0x3), SRC(PRED, 0), SRC(CONST, 6),   /* (p0) mov r0.xy */
    INS(40, 1), SRCSW(PRED, 0, 0x55),                                      /* if p0.y */
    INS(1, 2), DST(TEMP, 0, 0x8), SRC(CONST, 7),
    INS(43, 0),
    INS(1, 2), DST(COLOROUT, 0, 0xF), SRC(TEMP, 0),
    INS(1, 2), DST(9, 0, 0x1), SRCSW(TEMP, 0, XXXX),                       /* oDepth */
    END,
};

/* RE5VK2_FP16: que resultados saem com RelaxedPrecision (0). Conta as decorações e quantas caem em amostras de textura. */
static uint32_t relaxed(const uint32_t *code, size_t n, const vk2_dxso_variant *v, uint32_t *samples)
{
    static uint8_t on[4096];
    vk2_shader s;
    char err[256];
    memset(on, 0, sizeof on);
    *samples = 0;
    CHECK(vk2_dxso_compile(code, n, v, &s, err, sizeof err) == 0);
    uint32_t cnt = 0;
    for (size_t w = 5; w < s.nwords;) {
        uint32_t op = s.spv[w] & 0xFFFF, len = s.spv[w] >> 16;
        if (op == 71 && len == 3 && s.spv[w + 2] == 0) { cnt++; on[s.spv[w + 1] & 4095] = 1; }
        if (op >= 87 && op <= 94 && on[s.spv[w + 2] & 4095]) (*samples)++;
        w += len ? len : 1;
    }
    CHECK_EQ_U32(cnt, s.n_relaxed);
    if (validate(&s, "fp16") != 0) g_fail++;
    free(s.spv);
    return cnt;
}

#define PP (1u << 21)
static void run_fp16(void)
{
    const char *e = getenv("RE5VK2_FP16");
    const uint32_t lv = e ? (uint32_t)(*e - '0') : 0, on = lv != 0;
    const vk2_dxso_variant plain = {0}, dep = {.depth_samplers = 1};
    uint32_t t;
#define DCLS2D INS(31, 2), DCL(5, 0), DST(INPUT, 0, 0xF), INS(31, 2), DCLS(2), DST(SAMPLER, 0, 0xF)
#define RX(name, v) relaxed(name, sizeof name / 4, v, &t)
    /* texld_pp e mad_sat_pp: amostra, mul, add e clamp */
    static const uint32_t a[] = {PS3, DCLS2D, INS(66, 3), DST(TEMP, 0, 0xF) | PP, SRC(INPUT, 0), SRC(SAMPLER, 0),
                                 INS(4, 4), DSTSAT(COLOROUT, 0, 0xF) | PP, SRC(TEMP, 0), SRC(CONST, 0), SRC(CONST, 1), END};
    uint32_t n = RX(a, &plain);
    if (!getenv("RE5VK2_FLOATEMU")) CHECK_EQ_U32(n, on * 4u);
    CHECK_EQ_U32(t, on);
    n = RX(a, &dep);   /* comparação de sombra: a amostra fica em 32 bits */
    CHECK_EQ_U32(t, 0);
    /* sem _pp: nada */
    static const uint32_t b[] = {PS3, INS(5, 3), DST(COLOROUT, 0, 0xF), SRC(CONST, 0), SRC(CONST, 1), END};
    CHECK_EQ_U32(RX(b, &plain), 0);
    /* rcp_pp, rsq_pp e dp3_pp r, v, v (comprimento ao quadrado): 32 bits */
    static const uint32_t d[] = {PS3, INS(31, 2), DCL(5, 0), DST(INPUT, 0, 0xF), INS(8, 3), DST(TEMP, 0, 0xF) | PP, SRC(INPUT, 0), SRC(INPUT, 0),
                                 INS(7, 2), DST(TEMP, 0, 0xF) | PP, SRCSW(TEMP, 0, XXXX), INS(6, 2), DST(COLOROUT, 0, 0xF) | PP, SRCSW(TEMP, 0, XXXX), END};
    CHECK_EQ_U32(RX(d, &plain), 0);
    /* mul_pp que vira coordenada: 32 bits; regravado antes de virar: pode */
    static const uint32_t f[] = {PS3, DCLS2D, INS(5, 3), DST(TEMP, 1, 0x3) | PP, SRC(INPUT, 0), SRC(CONST, 0),
                                 INS(66, 3), DST(COLOROUT, 0, 0xF), SRC(TEMP, 1), SRC(SAMPLER, 0), END};
    CHECK_EQ_U32(RX(f, &plain), 0);
    static const uint32_t g[] = {PS3, DCLS2D, INS(5, 3), DST(TEMP, 1, 0x3) | PP, SRC(INPUT, 0), SRC(CONST, 0), INS(1, 2), DST(COLOROUT, 1, 0xF), SRC(TEMP, 1),
                                 INS(1, 2), DST(TEMP, 1, 0x3), SRC(INPUT, 0), INS(66, 3), DST(COLOROUT, 0, 0xF), SRC(TEMP, 1), SRC(SAMPLER, 0), END};
    CHECK((RX(g, &plain) != 0) == (on != 0));
    /* no loop, o uso como coordenada vem antes no texto */
    static const uint32_t h[] = {PS3, DCLS2D, INS(48, 5), DST(CONSTINT, 0, 0xF), 2, 0, 1, 0, INS(1, 2), DST(TEMP, 1, 0xF), SRC(INPUT, 0),
                                 INS(38, 1), SRC(CONSTINT, 0), INS(66, 3), DST(TEMP, 0, 0xF), SRC(TEMP, 1), SRC(SAMPLER, 0),
                                 INS(2, 3), DST(TEMP, 1, 0xF) | PP, SRC(TEMP, 1), SRC(CONST, 0), INS(39, 0), INS(1, 2), DST(COLOROUT, 0, 0xF), SRC(TEMP, 0), END};
    CHECK_EQ_U32(RX(h, &plain), 0);
    /* entrada _pp só no nível 2, e nunca se for coordenada */
    static const uint32_t v[] = {PS3, INS(31, 2), DCL(5, 0), DST(INPUT, 0, 0xF) | PP, INS(31, 2), DCL(10, 0), DST(INPUT, 1, 0xF) | PP,
                                 INS(31, 2), DCLS(2), DST(SAMPLER, 0, 0xF), INS(66, 3), DST(TEMP, 0, 0xF), SRC(INPUT, 0), SRC(SAMPLER, 0),
                                 INS(2, 3), DST(COLOROUT, 0, 0xF), SRC(TEMP, 0), SRC(INPUT, 1), END};
    CHECK_EQ_U32(RX(v, &plain), lv == 2);
    /* o VS nunca muda (a posição tem de bater entre a passada de profundidade e a de cor) */
    static const uint32_t vs[] = {VS3, INS(31, 2), DCL(0, 0), DST(INPUT, 0, 0xF), INS(31, 2), DCL(0, 0), DST(OUTPUT, 0, 0xF),
                                  INS(5, 3), DST(OUTPUT, 0, 0xF) | PP, SRC(INPUT, 0), SRC(CONST, 0), END};
    CHECK_EQ_U32(RX(vs, &plain), 0);
}

static void run_builtin(void)
{
    run_fp16();
    vk2_dxso_variant plain = {0}, depth = {.depth_samplers = 1u << 3, .alpha_func = 5 /* GREATER */};
    /* Adreno sem *SCALED: v1 sem sinal e v2 com sinal chegam como inteiro e viram float */
    vk2_dxso_variant ints = {.in_uint = 1u << 1, .in_sint = 1u << 2};
    check_shader("vs_basic", vs_basic, sizeof vs_basic / 4, &plain);
    check_shader("vs_basic (entradas inteiras)", vs_basic, sizeof vs_basic / 4, &ints);
    check_shader("ps_basic", ps_basic, sizeof ps_basic / 4, &plain);
    check_shader("ps_basic (profundidade + alpha test)", ps_basic, sizeof ps_basic / 4, &depth);
    check_shader("ps_flow", ps_flow, sizeof ps_flow / 4, &plain);

    vk2_shader s;
    char err[256];
    CHECK(vk2_dxso_compile(vs_basic, sizeof vs_basic / 4, &plain, &s, err, sizeof err) == 0);
    CHECK_EQ_U32(s.inputs, 0x7);
    CHECK_EQ_U32(s.in_usage[1], 5);
    CHECK_EQ_U32(s.pixel, 0);
    CHECK_EQ_U32(s.const_f, 256);   /* c[a0.x+10]: endereçamento relativo, o banco inteiro */
    {   /* posição Invariant (passada de profundidade + cor com VS diferentes precisa bater no Mali) */
        int inv = 0;
        for (size_t w = 5; w < s.nwords;) {
            uint32_t op = s.spv[w] & 0xFFFF, len = s.spv[w] >> 16;
            if (op == 71 && len >= 3 && s.spv[w + 2] == 18) inv++;
            w += len ? len : 1;
        }
        CHECK_EQ_U32(inv, 1);
        int any = 0;   /* posição com NaN em qualquer componente vira NaN inteira (Mali) */
        for (size_t w = 5; w < s.nwords;) {
            uint32_t op = s.spv[w] & 0xFFFF, len = s.spv[w] >> 16;
            if (op == 154) any++;
            w += len ? len : 1;
        }
        CHECK(any >= 1);
    }
    CHECK_EQ_U32(s.uses_i, 0);
    {   /* texkill antes de um texld: o OpKill tem que vir depois da última amostragem (senão o Mali
         * perde as derivadas do quad e o texld lê o mip errado nas bordas recortadas) */
        static const uint32_t ps_kill[] = {
            PS3,
            INS(31, 2), DCL(5, 0), DST(INPUT, 0, 0xF),
            INS(31, 2), DCLS(2), DST(SAMPLER, 0, 0xF),
            INS(66, 3), DST(TEMP, 0, 0xF), SRC(INPUT, 0), SRC(SAMPLER, 0),
            INS(2, 3), DST(TEMP, 1, 0xF), SRCSW(TEMP, 0, WWWW), SRC(CONST, 0),   /* r1 = a - c0 */
            INS(65, 1), DST(TEMP, 1, 0xF),                                       /* texkill r1 */
            INS(66, 3), DST(TEMP, 2, 0xF), SRC(INPUT, 0), SRC(SAMPLER, 0),       /* texld depois */
            INS(1, 2), DST(COLOROUT, 0, 0xF), SRC(TEMP, 2),
            END,
        };
        vk2_dxso_variant at = {.alpha_func = 7};
        for (int pass = 0; pass < 2; pass++) {
            vk2_shader k;
            CHECK(vk2_dxso_compile(ps_kill, sizeof ps_kill / 4, pass ? &at : &plain, &k, err, sizeof err) == 0);
            size_t last_sample = 0, first_kill = 0, kills = 0;
            for (size_t w = 5; w < k.nwords;) {
                uint32_t op = k.spv[w] & 0xFFFF, len = k.spv[w] >> 16;
                if (op >= 87 && op <= 90) last_sample = w;   /* OpImageSample* */
                if (op == 252) { kills++; if (!first_kill) first_kill = w; }
                w += len ? len : 1;
            }
            CHECK(kills >= 1);
            CHECK(first_kill > last_sample);
            {   /* contorno do discard ignorado (Mali < r40, Adreno 5xx): FragDepth + DepthUnchanged */
                int unchanged = 0, fragdepth = 0;
                for (size_t w = 5; w < k.nwords;) {
                    uint32_t op = k.spv[w] & 0xFFFF, len = k.spv[w] >> 16;
                    if (op == 16 && len >= 3 && k.spv[w + 2] == 16) unchanged++;
                    if (op == 71 && len >= 4 && k.spv[w + 2] == 11 && k.spv[w + 3] == 22) fragdepth++;
                    w += len ? len : 1;
                }
                /* DESLIGADO por padrao (suspeito de GPU hang); RE5VK2_KILL_DEPTH=1 liga */
                const char *kd = getenv("RE5VK2_KILL_DEPTH");
                uint32_t want = (kd && *kd == '1') ? 1u : 0u;
                CHECK_EQ_U32(unchanged, want);
                CHECK_EQ_U32(fragdepth, want);
            }
            if (validate(&k, pass ? "ps_kill (alpha test)" : "ps_kill") != 0) g_fail++;
            free(k.spv);
        }
    }
    {   /* mov oC0, c7 (+ c200 por def, que não vem do UBO): só c0..c7 */
        static const uint32_t ps_c7[] = {
            PS3,
            INS(81, 5), DST(CONST, 200, 0xF), 0u, 0u, 0u, 0u,
            INS(2, 3), DST(COLOROUT, 0, 0xF), SRC(CONST, 7), SRC(CONST, 200),
            END,
        };
        vk2_shader c7;
        CHECK(vk2_dxso_compile(ps_c7, sizeof ps_c7 / 4, &plain, &c7, err, sizeof err) == 0);
        CHECK_EQ_U32(c7.const_f, 8);
        CHECK_EQ_U32(c7.uses_i, 0);
        CHECK_EQ_U32(c7.uses_b, 0);
        free(c7.spv);
        /* rcp r0, c0 ; mov oC0, r0: o resultado sempre passa por FClamp
         * (GLSL.std.450 43) para não sair infinito, como na D3D9. */
        static const uint32_t ps_rcp[] = {
            PS3,
            INS(6, 2), DST(TEMP, 0, 0xF), SRCSW(CONST, 0, XXXX),
            INS(1, 2), DST(COLOROUT, 0, 0xF), SRC(TEMP, 0),
            END,
        };
        CHECK(vk2_dxso_compile(ps_rcp, sizeof ps_rcp / 4, &plain, &c7, err, sizeof err) == 0);
        /* com a guarda de NaN (RE5VK2_NANGUARD=1) o FClamp vira NClamp (81) */
        uint32_t want_clamp = nanguard_on() ? 81 : 43;
        int clamp = 0;
        for (size_t w = 5; w < c7.nwords;) {   /* OpExtInst = 12: [res type, res, set, inst, ...] */
            uint32_t op = c7.spv[w] & 0xFFFFu, len = c7.spv[w] >> 16;
            if (op == 12 && len >= 5 && c7.spv[w + 4] == want_clamp) clamp = 1;
            w += len ? len : 1;
        }
        CHECK(clamp);
        free(c7.spv);
    }
    {   /* mul r0, c0, c1: sem RE5VK2_FLOATEMU=1 é um OpFMul puro (como a DXVK); com ela, OpSelect (169) */
        static const uint32_t ps_mul[] = {
            PS3,
            INS(5, 3), DST(TEMP, 0, 0xF), SRC(CONST, 0), SRC(CONST, 1),
            INS(1, 2), DST(COLOROUT, 0, 0xF), SRC(TEMP, 0),
            END,
        };
        vk2_shader sm;
        CHECK(vk2_dxso_compile(ps_mul, sizeof ps_mul / 4, &plain, &sm, err, sizeof err) == 0);
        int sel = 0;
        for (size_t w = 5; w < sm.nwords;) {
            uint32_t op = sm.spv[w] & 0xFFFFu, len = sm.spv[w] >> 16;
            sel += op == 169;
            w += len ? len : 1;
        }
        const char *fe = getenv("RE5VK2_FLOATEMU");
        if (fe && *fe == '1') CHECK(sel >= 1);
        else CHECK_EQ_U32(sel, 0);
        free(sm.spv);
    }
    {   /* exp, lit, pow e _sat: com a guarda, NaN -> 0 por OpIsNan (156) e NClamp (81); sem ela (PC),
         * nenhum dos dois aparece (SPIR-V igual ao de antes da guarda). */
        static const uint32_t ps_nan[] = {
            PS3,
            INS(14, 2), DST(TEMP, 0, 0x1), SRCSW(CONST, 0, XXXX),                          /* exp r0.x */
            INS(16, 2), DST(TEMP, 1, 0xF), SRC(CONST, 1),                                  /* lit r1 */
            INS(32, 3), DST(TEMP, 0, 0x2), SRCSW(CONST, 2, XXXX), SRCSW(CONST, 3, XXXX),   /* pow r0.y */
            INS(2, 3), DST(TEMP, 1, 0xF), SRC(TEMP, 1), SRC(TEMP, 0),                      /* add r1 */
            INS(1, 2), DSTSAT(COLOROUT, 0, 0xF), SRC(TEMP, 1),                             /* mov_sat oC0 */
            END,
        };
        vk2_shader sn;
        check_shader("ps_nan", ps_nan, sizeof ps_nan / 4, &plain);
        CHECK(vk2_dxso_compile(ps_nan, sizeof ps_nan / 4, &plain, &sn, err, sizeof err) == 0);
        int isnan_n = 0, nclamp = 0;
        for (size_t w = 5; w < sn.nwords;) {
            uint32_t op = sn.spv[w] & 0xFFFFu, len = sn.spv[w] >> 16;
            isnan_n += op == 156;
            nclamp += op == 12 && len >= 5 && sn.spv[w + 4] == 81;
            w += len ? len : 1;
        }
        free(sn.spv);
        if (nanguard_on()) {
            CHECK(isnan_n >= 3);   /* exp, lit, pow */
            CHECK(nclamp >= 4);    /* os três + _sat */
        } else {
            CHECK_EQ_U32(isnan_n, 0);
            CHECK_EQ_U32(nclamp, 0);
        }
    }
    free(s.spv);
    {   /* entradas inteiras: um OpConvertUToF (112) e um OpConvertSToF (111) a mais */
        int u = 0, sg = 0, u0 = 0, sg0 = 0;
        vk2_shader si;
        CHECK(vk2_dxso_compile(vs_basic, sizeof vs_basic / 4, &ints, &si, err, sizeof err) == 0);
        for (size_t w = 5; w < si.nwords;) {
            uint32_t op = si.spv[w] & 0xFFFFu, len = si.spv[w] >> 16;
            u += op == 112;
            sg += op == 111;
            w += len ? len : 1;
        }
        free(si.spv);
        CHECK(vk2_dxso_compile(vs_basic, sizeof vs_basic / 4, &plain, &si, err, sizeof err) == 0);
        for (size_t w = 5; w < si.nwords;) {
            uint32_t op = si.spv[w] & 0xFFFFu, len = si.spv[w] >> 16;
            u0 += op == 112;
            sg0 += op == 111;
            w += len ? len : 1;
        }
        free(si.spv);
        CHECK(u > u0);
        CHECK(sg > sg0);
    }
    {   /* entrada UDEC3 (10-10-10-2): bitwise and/shift, OpConvertUToF e OpCompositeConstruct */
        vk2_dxso_variant udec = {.in_udec3 = 1u << 1};
        vk2_shader su;
        CHECK(vk2_dxso_compile(vs_basic, sizeof vs_basic / 4, &udec, &su, err, sizeof err) == 0);
        int band = 0, shift = 0, u2f = 0, comp = 0;
        for (size_t w = 5; w < su.nwords;) {
            uint32_t op = su.spv[w] & 0xFFFFu, len = su.spv[w] >> 16;
            band += op == 199;   /* SOpBitwiseAnd */
            shift += op == 194;  /* SOpShiftRightLogical */
            u2f += op == 112;    /* OpConvertUToF */
            comp += op == 80;    /* OpCompositeConstruct */
            w += len ? len : 1;
        }
        free(su.spv);
        CHECK(band >= 3);   /* x, y, z masked */
        CHECK(shift >= 2);  /* y (10) e z (20) shifts */
        CHECK(u2f >= 3);    /* x, y, z convertidos para float */
        CHECK(comp >= 1);   /* float4(x, y, z, 1.0f) */
    }
    CHECK(vk2_dxso_compile(ps_basic, sizeof ps_basic / 4, &plain, &s, err, sizeof err) == 0);
    CHECK_EQ_U32(s.samplers, 0xF);
    CHECK_EQ_U32(s.sampler_type[1], RE5VK2_TEX_CUBE);
    free(s.spv);
    CHECK(vk2_dxso_compile(ps_flow, sizeof ps_flow / 4, &plain, &s, err, sizeof err) == 0);
    CHECK_EQ_U32(s.writes_depth, 1);
    free(s.spv);

    /* Falhar alto: instrução sem tradução (call) diz qual e onde. */
    const uint32_t bad[] = {VS3, INS(25, 1), 0xA0000000u, END};
    CHECK(vk2_dxso_compile(bad, 4, &plain, &s, err, sizeof err) != 0);
    CHECK(strstr(err, "opcode 25") != NULL);
    const uint32_t sm2[] = {0xFFFF0200u, END};
    CHECK(vk2_dxso_compile(sm2, 2, &plain, &s, err, sizeof err) != 0);
}

static int run_dir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) {
        printf("pasta %s não abre\n", dir);
        return 1;
    }
    int n = 0;
    for (struct dirent *e; (e = readdir(d));) {
        size_t l = strlen(e->d_name);
        if (l < 8 || strcmp(e->d_name + l - 4, ".bin")) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        uint32_t *code = malloc(1u << 20);
        size_t nw = fread(code, 4, (1u << 20) / 4, f);
        fclose(f);
        vk2_dxso_variant v0 = {0}, v1 = {.depth_samplers = 0xFFFF, .alpha_func = 4};
        check_shader(e->d_name, code, nw, &v0);
        if (e->d_name[0] == 'p') check_shader(e->d_name, code, nw, &v1);
        free(code);
        n++;
    }
    closedir(d);
    printf("%d shaders, %d falhas\n", n, g_fail);
    return g_fail ? 1 : 0;
}

int main(int argc, char **argv)
{
    g_val = getenv("RE5_SPIRV_VAL");
    if (g_val && !*g_val) g_val = NULL;
    if (argc > 1) return run_dir(argv[1]);
    run_builtin();
    CHECK_EQ_U32(g_fail, 0);
    CHECK_DONE();
}
