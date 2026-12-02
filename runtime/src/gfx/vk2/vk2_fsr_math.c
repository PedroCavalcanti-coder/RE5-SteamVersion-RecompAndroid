/* vk2_fsr_math.c - ver vk2_fsr_math.h. Sem Vulkan nem estado do device: tudo testável no host. */
#include "vk2_fsr_math.h"

#include <math.h>
#include <stdlib.h>

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* strtod que só aceita o número inteiro (sem lixo depois); 0 = inválido. */
static int parse_num(const char *s, double *out)
{
    if (!s || !*s) return 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s) return 0;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
    if (*end) return 0;
    if (v != v) return 0;   /* nan */
    *out = v;
    return 1;
}

void vk2_fsr_parse_opts(const char *fsr, const char *sharp, const char *scale, const char *fill, vk2_fsr_opts *o)
{
    o->enabled = fsr && fsr[0] == '1';
    o->fill = fill && fill[0] == '1';
    double v;
    o->sharp = VK2_FSR_SHARP_DEFAULT;
    if (parse_num(sharp, &v)) o->sharp = clampf((float)v, 0.0f, 1.0f);
    o->scale = 0.0f;
    if (parse_num(scale, &v)) {
        if (v > 1.0 && v <= 100.0) v /= 100.0;   /* "67" = 67% */
        if (v > 0.0) o->scale = clampf((float)v, VK2_FSR_SCALE_MIN, 1.0f);
    }
}

const vk2_fsr_opts *vk2_fsr_options(void)
{
    static vk2_fsr_opts o;
    static int done;
    if (!done) {
        vk2_fsr_parse_opts(getenv("RE5VK2_FSR"), getenv("RE5VK2_FSR_SHARP"), getenv("RE5VK2_FSR_SCALE"),
                           getenv("RE5VK2_FSR_FILL"), &o);
        done = 1;
    }
    return &o;
}

vk2_fsr_rect vk2_fsr_fit(uint32_t src_w, uint32_t src_h, uint32_t dst_w, uint32_t dst_h, int fill)
{
    vk2_fsr_rect r = {0, 0, dst_w, dst_h};
    if (fill || !src_w || !src_h || !dst_w || !dst_h) return r;
    const uint64_t a = (uint64_t)src_w * dst_h, b = (uint64_t)dst_w * src_h;
    if (a == b) return r;
    if (a > b) {   /* a origem é mais larga que a saída: ocupa a largura toda, sobram barras em cima e embaixo */
        r.w = dst_w;
        r.h = (uint32_t)(((uint64_t)dst_w * src_h + src_w / 2) / src_w);
        if (r.h < 1) r.h = 1;
        if (r.h > dst_h) r.h = dst_h;
    } else {       /* mais alta: ocupa a altura toda, barras dos lados */
        r.h = dst_h;
        r.w = (uint32_t)(((uint64_t)dst_h * src_w + src_h / 2) / src_h);
        if (r.w < 1) r.w = 1;
        if (r.w > dst_w) r.w = dst_w;
    }
    r.x = (int32_t)((dst_w - r.w) / 2);
    r.y = (int32_t)((dst_h - r.h) / 2);
    return r;
}

int vk2_fsr_needed(uint32_t src_w, uint32_t src_h, const vk2_fsr_rect *r)
{
    return r->w != src_w || r->h != src_h;
}

void vk2_fsr_easu_const(float out[16], uint32_t src_w, uint32_t src_h, const vk2_fsr_rect *r)
{
    const float iw = (float)src_w, ih = (float)src_h;
    const float rw = 1.0f / (float)r->w, rh = 1.0f / (float)r->h;
    const float px = 1.0f / iw, py = 1.0f / ih;
    /* con0: posição de saída -> posição de pixel na origem (centro do pixel de saída no espaço da origem) */
    out[0] = iw * rw;
    out[1] = ih * rh;
    out[2] = 0.5f * iw * rw - 0.5f;
    out[3] = 0.5f * ih * rh - 0.5f;
    /* con1: pixel -> espaço normalizado; centros do gather4 em relação ao primeiro tap */
    out[4] = px;
    out[5] = py;
    out[6] = 1.0f * px;
    out[7] = -1.0f * py;
    /* con2, con3: os outros três gathers a partir do primeiro */
    out[8] = -1.0f * px;
    out[9] = 2.0f * py;
    out[10] = 1.0f * px;
    out[11] = 2.0f * py;
    out[12] = 0.0f * px;
    out[13] = 4.0f * py;
    out[14] = (float)r->x;   /* origem do retângulo de saída (não é da AMD: o shader tira de gl_FragCoord) */
    out[15] = (float)r->y;
}

int vk2_fsr_rcas_on(float sharp) { return sharp > 0.001f; }

float vk2_fsr_rcas_atten(float sharp)
{
    sharp = clampf(sharp, 0.0f, 1.0f);
    return exp2f(-(1.0f - sharp) * 2.0f);
}

static uint32_t even_round(double v)
{
    long n = (long)floor(v / 2.0 + 0.5) * 2;
    return n < 2 ? 2u : (uint32_t)n;
}

void vk2_fsr_internal_res(uint32_t screen_w, uint32_t screen_h, float scale, uint32_t aspect_w, uint32_t aspect_h,
                          uint32_t *out_w, uint32_t *out_h)
{
    (void)screen_w;
    if (!aspect_w || !aspect_h) { aspect_w = 16; aspect_h = 9; }
    scale = clampf(scale, VK2_FSR_SCALE_MIN, 1.0f);
    const uint32_t h = even_round((double)screen_h * scale);
    *out_h = h;
    *out_w = even_round((double)h * aspect_w / aspect_h);
}
