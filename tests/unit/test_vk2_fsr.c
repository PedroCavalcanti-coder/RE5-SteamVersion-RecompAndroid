/*
 * test_vk2_fsr.c - parte pura do FSR 1.0 do vk2 (runtime/src/gfx/vk2/vk2_fsr_math.c) e sanidade do SPIR-V embutido
 * (vk2_fsr_spv.h). Sem GPU: o desenho em si só se confere no aparelho (docs/INTEGRACAO_FSR.md).
 */
#include <math.h>
#include <string.h>

#include "check.h"
#include "../../runtime/src/gfx/vk2/vk2_fsr_math.h"
#include "../../runtime/src/gfx/vk2/vk2_fsr_spv.h"

static int near_eq(float a, float b) { return fabsf(a - b) < 1e-5f; }

static void test_opts(void)
{
    vk2_fsr_opts o;
    vk2_fsr_parse_opts(NULL, NULL, NULL, NULL, &o);   /* padrão: desligado, nitidez 0,6, sem escala, mantém proporção */
    CHECK(!o.enabled);
    CHECK(near_eq(o.sharp, VK2_FSR_SHARP_DEFAULT));
    CHECK(near_eq(o.scale, 0.0f));
    CHECK(!o.fill);

    vk2_fsr_parse_opts("1", "0.25", "0.67", "1", &o);
    CHECK(o.enabled);
    CHECK(near_eq(o.sharp, 0.25f));
    CHECK(near_eq(o.scale, 0.67f));
    CHECK(o.fill);

    vk2_fsr_parse_opts("0", "", "", "0", &o);
    CHECK(!o.enabled);
    CHECK(near_eq(o.sharp, VK2_FSR_SHARP_DEFAULT));   /* vazio = padrão */

    vk2_fsr_parse_opts("1", "7", "0.01", NULL, &o);   /* limitados */
    CHECK(near_eq(o.sharp, 1.0f));
    CHECK(near_eq(o.scale, VK2_FSR_SCALE_MIN));
    vk2_fsr_parse_opts("1", "-3", "5", NULL, &o);     /* 5 = 5%: sobe para o mínimo */
    CHECK(near_eq(o.sharp, 0.0f));
    CHECK(near_eq(o.scale, VK2_FSR_SCALE_MIN));

    vk2_fsr_parse_opts("1", "abc", "67", NULL, &o);   /* lixo vira o padrão; 67 = 67% */
    CHECK(near_eq(o.sharp, VK2_FSR_SHARP_DEFAULT));
    CHECK(near_eq(o.scale, 0.67f));
    vk2_fsr_parse_opts("1", "0.5x", "nan", NULL, &o);
    CHECK(near_eq(o.sharp, VK2_FSR_SHARP_DEFAULT));
    CHECK(near_eq(o.scale, 0.0f));
    vk2_fsr_parse_opts("yes", NULL, NULL, NULL, &o);  /* só "1" liga */
    CHECK(!o.enabled);
}

static void check_rect(vk2_fsr_rect r, int x, int y, unsigned w, unsigned h)
{
    CHECK_EQ_U32(r.x, x);
    CHECK_EQ_U32(r.y, y);
    CHECK_EQ_U32(r.w, w);
    CHECK_EQ_U32(r.h, h);
}

static void test_fit(void)
{
    /* 16:9 na tela 19,5:9 do A54: barras dos lados */
    check_rect(vk2_fsr_fit(1280, 720, 2340, 1080, 0), 210, 0, 1920, 1080);
    /* 4:3 (benchmark 800x600) */
    check_rect(vk2_fsr_fit(800, 600, 2340, 1080, 0), 450, 0, 1440, 1080);
    /* mais larga que a tela: barras em cima e embaixo */
    check_rect(vk2_fsr_fit(2560, 1080, 1920, 1080, 0), 0, 135, 1920, 810);
    /* mesma proporção: tela inteira */
    check_rect(vk2_fsr_fit(1280, 720, 1920, 1080, 0), 0, 0, 1920, 1080);
    /* esticar */
    check_rect(vk2_fsr_fit(1280, 720, 2340, 1080, 1), 0, 0, 2340, 1080);
    /* entradas degeneradas não dividem por zero */
    check_rect(vk2_fsr_fit(0, 0, 640, 480, 0), 0, 0, 640, 480);
    /* o retângulo nunca passa da saída nem some */
    vk2_fsr_rect r = vk2_fsr_fit(1, 4000, 3, 3, 0);
    CHECK(r.w >= 1 && r.h >= 1 && r.w <= 3 && r.h <= 3);
    CHECK(r.x >= 0 && r.y >= 0 && r.x + (int)r.w <= 3 && r.y + (int)r.h <= 3);

    vk2_fsr_rect same = vk2_fsr_fit(1920, 1080, 1920, 1080, 0);
    CHECK(!vk2_fsr_needed(1920, 1080, &same));
    vk2_fsr_rect up = vk2_fsr_fit(1280, 720, 1920, 1080, 0);
    CHECK(vk2_fsr_needed(1280, 720, &up));
    /* 1:1 com barras: o tamanho não muda (needed = 0), mas o retângulo não é a tela: o Present ainda desenha nele */
    vk2_fsr_rect bars = vk2_fsr_fit(1920, 1080, 2340, 1080, 0);
    CHECK(!vk2_fsr_needed(1920, 1080, &bars));
    CHECK(bars.x == 210);
}

static void test_const(void)
{
    float c[16];
    vk2_fsr_rect r = {210, 0, 1920, 1080};
    vk2_fsr_easu_const(c, 1280, 720, &r);
    CHECK(near_eq(c[0], 1280.0f / 1920.0f));
    CHECK(near_eq(c[1], 720.0f / 1080.0f));
    CHECK(near_eq(c[2], 0.5f * 1280.0f / 1920.0f - 0.5f));
    CHECK(near_eq(c[3], 0.5f * 720.0f / 1080.0f - 0.5f));
    CHECK(near_eq(c[4], 1.0f / 1280.0f));
    CHECK(near_eq(c[5], 1.0f / 720.0f));
    CHECK(near_eq(c[6], 1.0f / 1280.0f));
    CHECK(near_eq(c[7], -1.0f / 720.0f));
    CHECK(near_eq(c[8], -1.0f / 1280.0f));
    CHECK(near_eq(c[9], 2.0f / 720.0f));
    CHECK(near_eq(c[10], 1.0f / 1280.0f));
    CHECK(near_eq(c[11], 2.0f / 720.0f));
    CHECK(near_eq(c[12], 0.0f));
    CHECK(near_eq(c[13], 4.0f / 720.0f));
    CHECK(near_eq(c[14], 210.0f));
    CHECK(near_eq(c[15], 0.0f));

    CHECK(near_eq(vk2_fsr_rcas_atten(1.0f), 1.0f));
    CHECK(near_eq(vk2_fsr_rcas_atten(0.5f), 0.5f));
    CHECK(near_eq(vk2_fsr_rcas_atten(0.0f), 0.25f));
    CHECK(near_eq(vk2_fsr_rcas_atten(9.0f), 1.0f));
    CHECK(vk2_fsr_rcas_on(0.6f));
    CHECK(!vk2_fsr_rcas_on(0.0f));
}

static void test_internal_res(void)
{
    uint32_t w, h;
    vk2_fsr_internal_res(2340, 1080, 0.50f, 16, 9, &w, &h);
    CHECK_EQ_U32(w, 960);
    CHECK_EQ_U32(h, 540);
    vk2_fsr_internal_res(2340, 1080, 0.59f, 16, 9, &w, &h);
    CHECK_EQ_U32(h, 638);
    CHECK_EQ_U32(w, 1134);
    vk2_fsr_internal_res(2340, 1080, 0.67f, 16, 9, &w, &h);
    CHECK_EQ_U32(h, 724);
    CHECK_EQ_U32(w, 1288);
    vk2_fsr_internal_res(2340, 1080, 0.77f, 16, 9, &w, &h);
    CHECK_EQ_U32(h, 832);
    CHECK_EQ_U32(w, 1480);
    vk2_fsr_internal_res(2340, 1080, 1.0f, 16, 9, &w, &h);
    CHECK_EQ_U32(h, 1080);
    CHECK_EQ_U32(w, 1920);
    vk2_fsr_internal_res(2340, 1080, 0.05f, 16, 9, &w, &h);   /* limitado ao mínimo (25%) */
    CHECK_EQ_U32(h, 270);
    CHECK_EQ_U32(w, 480);
    vk2_fsr_internal_res(2340, 1080, 0.5f, 0, 0, &w, &h);     /* sem proporção: 16:9 */
    CHECK_EQ_U32(w, 960);
    CHECK((w & 1) == 0 && (h & 1) == 0);
}

/* O SPIR-V embutido: cabeçalho certo e só as capacidades que o Vulkan 1.0 garante (Shader, ImageQuery). */
static void check_spv(const uint32_t *w, size_t bytes, const char *name)
{
    const size_t n = bytes / 4;
    CHECK(bytes % 4 == 0);
    CHECK(n > 100);
    CHECK_EQ_U32(w[0], 0x07230203u);
    CHECK_EQ_U32(w[1], 0x00010000u);   /* SPIR-V 1.0 (--target-env=vulkan1.0) */
    CHECK(w[3] > 0 && w[3] < 100000);  /* bound */
    size_t i = 5;
    int caps = 0;
    while (i < n && (w[i] & 0xFFFFu) == 17u) {   /* OpCapability */
        const uint32_t cap = w[i + 1];
        if (cap != 1u && cap != 50u) {
            fprintf(stderr, "%s: capacidade %u inesperada\n", name, cap);
            check_failures++;
        }
        caps++;
        i += (w[i] >> 16);
    }
    CHECK(caps >= 1);
    /* o fluxo anda por instruções de tamanho válido até o fim exato */
    size_t j = 5;
    while (j < n) {
        const uint32_t wc = w[j] >> 16;
        if (!wc) {
            check_failures++;
            fprintf(stderr, "%s: instrução de 0 palavras em %zu\n", name, j);
            break;
        }
        j += wc;
    }
    CHECK_EQ_U32(j, n);
}

int main(void)
{
    test_opts();
    test_fit();
    test_const();
    test_internal_res();
    check_spv(k_fsr_easu_spv, sizeof k_fsr_easu_spv, "easu");
    check_spv(k_fsr_rcas_spv, sizeof k_fsr_rcas_spv, "rcas");
    CHECK_DONE();
}
