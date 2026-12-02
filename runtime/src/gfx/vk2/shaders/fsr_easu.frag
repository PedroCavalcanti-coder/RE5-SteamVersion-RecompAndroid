// FSR 1.0 EASU (Edge Adaptive Spatial Upsampling) para o Present do vk2.
//
// Adaptado do FidelityFX FSR 1.0 (ffx_fsr1.h, FsrEasuF) da AMD, Copyright (c) 2021 Advanced Micro Devices, Inc.,
// licença MIT (third_party/FidelityFX-FSR/LICENSE.txt, THIRD_PARTY_NOTICES.txt). Só a versão de 32 bits, com
// gather4 (textureGather) e as aproximações de rcp/rsq da AMD.
//
// Entrada: o back buffer do jogo (UNORM, espaço gama, como o FSR 1.0 espera), sampler com CLAMP_TO_EDGE.
// Saída: o retângulo (viewport) da imagem de destino; con3.zw = origem desse retângulo na imagem.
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

float aprx_lo_rcp(float a) { return uintBitsToFloat(0x7ef07ebbu - floatBitsToUint(a)); }
float aprx_lo_rsq(float a) { return uintBitsToFloat(0x5f347d74u - (floatBitsToUint(a) >> 1u)); }

// Um tap do kernel (lanczos2 aproximado, sem sin/rcp/sqrt).
void easu_tap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c)
{
    vec2 v;
    v.x = (off.x * dir.x) + (off.y * dir.y);
    v.y = (off.x * -dir.y) + (off.y * dir.x);
    v *= len;
    float d2 = v.x * v.x + v.y * v.y;
    d2 = min(d2, clp);
    float wB = 2.0 / 5.0 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 25.0 / 16.0 * wB - (25.0 / 16.0 - 1.0);
    float w = wB * wA;
    aC += c * w;
    aW += w;
}

// Direção e comprimento do gradiente, ponderados pelo peso bilinear do quadrante (s t / u v).
void easu_set(inout vec2 dir, inout float len, vec2 pp, bool biS, bool biT, bool biU, bool biV,
              float lA, float lB, float lC, float lD, float lE)
{
    float w = 0.0;
    if (biS) w = (1.0 - pp.x) * (1.0 - pp.y);
    if (biT) w = pp.x * (1.0 - pp.y);
    if (biU) w = (1.0 - pp.x) * pp.y;
    if (biV) w = pp.x * pp.y;
    float dc = lD - lC;
    float cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = aprx_lo_rcp(lenX);
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);
    lenX *= lenX;
    len += lenX * w;
    float ec = lE - lC;
    float ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = aprx_lo_rcp(lenY);
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);
    lenY *= lenY;
    len += lenY * w;
}

void main()
{
    ivec2 ip = ivec2(floor(gl_FragCoord.xy - pc.con3.zw));
    // Posição do 'f' (o pixel da origem mais próximo) e fração dentro dele.
    vec2 pp = vec2(ip) * pc.con0.xy + pc.con0.zw;
    vec2 fp = floor(pp);
    pp -= fp;

    // Kernel de 12 taps (gather4 em 4 pontos):
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    vec2 p0 = fp * pc.con1.xy + pc.con1.zw;
    vec2 p1 = p0 + pc.con2.xy;
    vec2 p2 = p0 + pc.con2.zw;
    vec2 p3 = p0 + pc.con3.xy;
    vec4 bczzR = textureGather(u_tex, p0, 0);
    vec4 bczzG = textureGather(u_tex, p0, 1);
    vec4 bczzB = textureGather(u_tex, p0, 2);
    vec4 ijfeR = textureGather(u_tex, p1, 0);
    vec4 ijfeG = textureGather(u_tex, p1, 1);
    vec4 ijfeB = textureGather(u_tex, p1, 2);
    vec4 klhgR = textureGather(u_tex, p2, 0);
    vec4 klhgG = textureGather(u_tex, p2, 1);
    vec4 klhgB = textureGather(u_tex, p2, 2);
    vec4 zzonR = textureGather(u_tex, p3, 0);
    vec4 zzonG = textureGather(u_tex, p3, 1);
    vec4 zzonB = textureGather(u_tex, p3, 2);

    // Luma aproximada (vezes 2).
    vec4 bczzL = bczzB * 0.5 + (bczzR * 0.5 + bczzG);
    vec4 ijfeL = ijfeB * 0.5 + (ijfeR * 0.5 + ijfeG);
    vec4 klhgL = klhgB * 0.5 + (klhgR * 0.5 + klhgG);
    vec4 zzonL = zzonB * 0.5 + (zzonR * 0.5 + zzonG);
    float bL = bczzL.x;
    float cL = bczzL.y;
    float iL = ijfeL.x;
    float jL = ijfeL.y;
    float fL = ijfeL.z;
    float eL = ijfeL.w;
    float kL = klhgL.x;
    float lL = klhgL.y;
    float hL = klhgL.z;
    float gL = klhgL.w;
    float oL = zzonL.z;
    float nL = zzonL.w;

    vec2 dir = vec2(0.0);
    float len = 0.0;
    easu_set(dir, len, pp, true, false, false, false, bL, eL, fL, gL, jL);
    easu_set(dir, len, pp, false, true, false, false, cL, fL, gL, hL, kL);
    easu_set(dir, len, pp, false, false, true, false, fL, iL, jL, kL, nL);
    easu_set(dir, len, pp, false, false, false, true, gL, jL, kL, lL, oL);

    // Normaliza (aproximado) e limpa perto de zero.
    vec2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    bool zro = dirR < (1.0 / 32768.0);
    dirR = aprx_lo_rsq(dirR);
    dirR = zro ? 1.0 : dirR;
    dir.x = zro ? 1.0 : dir.x;
    dir *= vec2(dirR);
    // {0..2} -> {0..1}, com quadrado.
    len = len * 0.5;
    len *= len;
    // Alonga o kernel (1,0 na vertical/horizontal até sqrt(2) na diagonal).
    float stretch = (dir.x * dir.x + dir.y * dir.y) * aprx_lo_rcp(max(abs(dir.x), abs(dir.y)));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 + -0.5 * len);
    // A janela se desloca com a quantidade de borda.
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = aprx_lo_rcp(lob);

    // Mínimo e máximo dos 4 vizinhos mais próximos (anti-ringing).
    vec3 min4 = min(min(min(vec3(ijfeR.z, ijfeG.z, ijfeB.z), vec3(klhgR.w, klhgG.w, klhgB.w)),
                        vec3(ijfeR.y, ijfeG.y, ijfeB.y)), vec3(bczzR.x, bczzG.x, bczzB.x));
    vec3 max4 = max(max(max(vec3(ijfeR.z, ijfeG.z, ijfeB.z), vec3(klhgR.w, klhgG.w, klhgB.w)),
                        vec3(ijfeR.y, ijfeG.y, ijfeB.y)), vec3(bczzR.x, bczzG.x, bczzB.x));

    vec3 aC = vec3(0.0);
    float aW = 0.0;
    easu_tap(aC, aW, vec2( 0.0, -1.0) - pp, dir, len2, lob, clp, vec3(bczzR.x, bczzG.x, bczzB.x)); // b
    easu_tap(aC, aW, vec2( 1.0, -1.0) - pp, dir, len2, lob, clp, vec3(bczzR.y, bczzG.y, bczzB.y)); // c
    easu_tap(aC, aW, vec2(-1.0,  1.0) - pp, dir, len2, lob, clp, vec3(ijfeR.x, ijfeG.x, ijfeB.x)); // i
    easu_tap(aC, aW, vec2( 0.0,  1.0) - pp, dir, len2, lob, clp, vec3(ijfeR.y, ijfeG.y, ijfeB.y)); // j
    easu_tap(aC, aW, vec2( 0.0,  0.0) - pp, dir, len2, lob, clp, vec3(ijfeR.z, ijfeG.z, ijfeB.z)); // f
    easu_tap(aC, aW, vec2(-1.0,  0.0) - pp, dir, len2, lob, clp, vec3(ijfeR.w, ijfeG.w, ijfeB.w)); // e
    easu_tap(aC, aW, vec2( 1.0,  1.0) - pp, dir, len2, lob, clp, vec3(klhgR.x, klhgG.x, klhgB.x)); // k
    easu_tap(aC, aW, vec2( 2.0,  1.0) - pp, dir, len2, lob, clp, vec3(klhgR.y, klhgG.y, klhgB.y)); // l
    easu_tap(aC, aW, vec2( 2.0,  0.0) - pp, dir, len2, lob, clp, vec3(klhgR.z, klhgG.z, klhgB.z)); // h
    easu_tap(aC, aW, vec2( 1.0,  0.0) - pp, dir, len2, lob, clp, vec3(klhgR.w, klhgG.w, klhgB.w)); // g
    easu_tap(aC, aW, vec2( 1.0,  2.0) - pp, dir, len2, lob, clp, vec3(zzonR.z, zzonG.z, zzonB.z)); // o
    easu_tap(aC, aW, vec2( 0.0,  2.0) - pp, dir, len2, lob, clp, vec3(zzonR.w, zzonG.w, zzonB.w)); // n

    // Normaliza e tira o ringing.
    vec3 pix = min(max4, max(min4, aC * (1.0 / aW)));
    o_color = vec4(pix, 1.0);
}
