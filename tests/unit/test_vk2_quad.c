/* test_vk2_quad.c - contas do vk2_quad.h: quem é reconhecido, coordenada de cada amostra e filtro. A imagem é comparada na
 * GPU com os shaders do jogo por test_vk2_quad_gpu.c. */
#include <stdio.h>

#include "check.h"
#include "../../runtime/src/gfx/vk2/vk2_quad.h"

static int near_(float a, float b) { return fabsf(a - b) < 1e-5f; }

int main(void)
{
    CHECK(sizeof(vk2_quad_push) == 92 && sizeof(vk2_quad_push) <= 128);   /* igual ao bloco do shader; 128 é o mínimo do Vulkan */
    for (int i = 0; i < VK2_QUAD_IDS; i++) {
        CHECK(vk2_quad_find(vk2_quad_ids[i].ps, vk2_quad_ids[i].ndw) == i);
        CHECK(vk2_quad_find(vk2_quad_ids[i].ps, vk2_quad_ids[i].ndw + 1) == -1);   /* mesmo hash, outro shader */
        CHECK(vk2_quad_ids[i].mode < VK2_QUAD_MODES);
    }
    CHECK(vk2_quad_find(0xAF2736C2u, 79) == -1);   /* esse é do vk2_mipgen.h */

    CHECK(vk2_quad_target_ok(160, 90) && vk2_quad_target_ok(320, 180) && vk2_quad_target_ok(64, 64) && vk2_quad_target_ok(4, 4));
    CHECK(!vk2_quad_target_ok(256, 256) && !vk2_quad_target_ok(640, 360) && !vk2_quad_target_ok(65536, 65536));

    const float o = 1.0f / 16;   /* alvo 16x16, meio pixel do D3D9 na posição */
    const float q[4][4] = {{-1 - o, 1 + o, 0, 0}, {1 - o, 1 + o, 1, 0}, {-1 - o, -1 + o, 0, 1}, {1 - o, -1 + o, 1, 1}};
    float vs[3][4] = {{16, 16, 1.0f / 64, 1.0f / 64}, {0, 0, 0, 0}, {1, 1, 0, 0}};
    float ps[4][4] = {{0.5f, 0, 0, 0}};
    vk2_quad_push p;
    CHECK(vk2_quad_taps(VK2_QUAD_AVG16, q, 4, 16, 16, (const float (*)[4])vs, (const float (*)[4])ps, &p));
    CHECK(near_(p.t[0][0], o / 2) && near_(p.t[0][1], o) && near_(p.texel[0], 1.0f / 64) && p.size[0] == 16 && p.mode == VK2_QUAD_AVG16);
    CHECK(near_(p.k, 1.0f));

    /* amostras deslocadas; o VS prende no canto direito e o passo por pixel encolhe junto */
    vs[2][0] = vs[2][1] = 1.0f;
    CHECK(vk2_quad_taps(VK2_QUAD_LOG4, q, 4, 16, 16, (const float (*)[4])vs, (const float (*)[4])ps, &p));
    CHECK(near_(p.k, 0.5f) && near_(p.t[0][1], o));
    CHECK(near_(p.t[1][1], (1.0f - 1.0f / 128) * o) && near_(p.t[1][0], 1.0f / 128 + (1.0f - 1.0f / 128) * o / 2));
    CHECK(near_(p.t[1][3], o) && near_(p.t[2][1], o) && near_(p.t[2][3], p.t[1][1]) && near_(p.t[3][1], p.t[1][1]) && near_(p.t[3][3], p.t[1][1]));

    ps[0][0] = -0.01f; ps[1][1] = 0.02f; ps[2][0] = 0.03f; ps[3][1] = -0.04f;
    CHECK(vk2_quad_taps(VK2_QUAD_BOX4, q, 4, 16, 16, (const float (*)[4])vs, (const float (*)[4])ps, &p));
    CHECK(near_(p.t[0][0], o / 2 - 0.01f) && near_(p.t[1][2], o / 2 + 0.02f) && near_(p.t[2][0], o / 2 + 0.03f) && near_(p.t[3][2], o / 2 - 0.04f));

    const float half[4][4] = {{-1, 1, 0, 0}, {0, 1, 1, 0}, {-1, -1, 0, 1}, {0, -1, 1, 1}};
    CHECK(!vk2_quad_taps(VK2_QUAD_COPY, half, 4, 16, 16, (const float (*)[4])vs, (const float (*)[4])ps, &p));
    CHECK(!vk2_quad_taps(VK2_QUAD_COPY, q, 3, 16, 16, (const float (*)[4])vs, (const float (*)[4])ps, &p));

    const float t[4] = {0, 1.0f / 64, 0, 1.0f / 64};
    CHECK(vk2_quad_lod(t, 160, 90, 0) == 1.0f && vk2_quad_lod(t, 32, 32, 0) == 0.0f);
    CHECK(vk2_quad_lod(t, 64, 64, 1) == 0.0f && vk2_quad_lod(t, 64, 64, 0) < 0.0f);
    /* 64 -> 16 com o centro do pixel no meio: 4i + 2 é divisa; 1:1 cai no centro do texel */
    vs[0][2] = vs[0][3] = 1.0f / 16;
    CHECK(vk2_quad_taps(VK2_QUAD_AVG16, q, 4, 16, 16, (const float (*)[4])vs, (const float (*)[4])ps, &p) && vk2_quad_tie(&p, 64, 64));
    CHECK(vk2_quad_taps(VK2_QUAD_COPY, q, 4, 16, 16, (const float (*)[4])vs, (const float (*)[4])ps, &p) && !vk2_quad_tie(&p, 16, 16));
    CHECK(!vk2_quad_tie(&p, 48, 48) && vk2_quad_tie(&p, 32, 32));   /* redução ímpar cai no centro, par na divisa */
    CHECK_DONE();
}
