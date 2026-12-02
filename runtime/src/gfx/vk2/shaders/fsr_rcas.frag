// FSR 1.0 RCAS (Robust Contrast Adaptive Sharpening) para o Present do vk2.
//
// Adaptado do FidelityFX FSR 1.0 (ffx_fsr1.h, FsrRcasF) da AMD, Copyright (c) 2021 Advanced Micro Devices, Inc.,
// licença MIT (third_party/FidelityFX-FSR/LICENSE.txt, THIRD_PARTY_NOTICES.txt). Sem a remoção de ruído (o
// FSR_RCAS_DENOISE da AMD vem desligado), e com os divisores protegidos do zero (a AMD confia no rcp do hardware).
//
// Entrada: a saída do EASU (mesmo tamanho do retângulo de destino). Saída: o retângulo na imagem da swapchain;
// con0.x = atenuação (exp2(-paradas)), con3.zw = origem do retângulo na imagem.
// Gerar o SPIR-V: python3 scripts/gen_vk2_fsr_spv.py
#version 450

layout(set = 0, binding = 0) uniform sampler2D u_tex;
layout(push_constant) uniform PC {
    vec4 con0;
    vec4 con1;
    vec4 con2;
    vec4 con3;
} pc;
layout(location = 0) out vec4 o_color;

const float FSR_RCAS_LIMIT = 0.25 - (1.0 / 16.0);

float aprx_med_rcp(float a)
{
    float b = uintBitsToFloat(0x7ef19fffu - floatBitsToUint(a));
    return b * (-b * a + 2.0);
}

vec3 load_px(ivec2 p, ivec2 sz)
{
    return texelFetch(u_tex, clamp(p, ivec2(0), sz - ivec2(1)), 0).rgb;
}

void main()
{
    ivec2 sp = ivec2(floor(gl_FragCoord.xy - pc.con3.zw));
    ivec2 sz = textureSize(u_tex, 0);
    //    b
    //  d e f
    //    h
    vec3 b = load_px(sp + ivec2(0, -1), sz);
    vec3 d = load_px(sp + ivec2(-1, 0), sz);
    vec3 e = load_px(sp, sz);
    vec3 f = load_px(sp + ivec2(1, 0), sz);
    vec3 h = load_px(sp + ivec2(0, 1), sz);

    // Mínimo e máximo do anel (b d f h).
    vec3 mn4 = min(min(min(b, d), f), h);
    vec3 mx4 = max(max(max(b, d), f), h);

    // Limitadores: quanto o pixel central pode ganhar sem estourar 0 nem 1.
    vec3 hitMin = min(mn4, e) / max(4.0 * mx4, vec3(1.0e-5));
    vec3 hitMax = (1.0 - max(mx4, e)) / min(4.0 * mn4 - 4.0, vec3(-1.0e-5));
    vec3 lobeRGB = max(-hitMin, hitMax);
    float lobe = max(-FSR_RCAS_LIMIT, min(max(max(lobeRGB.r, lobeRGB.g), lobeRGB.b), 0.0)) * pc.con0.x;

    // O rcp de precisão média evita variação de tom visível.
    float rcpL = aprx_med_rcp(4.0 * lobe + 1.0);
    vec3 pix = (lobe * b + lobe * d + lobe * h + lobe * f + e) * rcpL;
    o_color = vec4(pix, 1.0);
}
