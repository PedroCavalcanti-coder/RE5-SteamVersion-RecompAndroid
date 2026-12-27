/* test_vk2_mipgen.c - reconhecer o quad de um nível de mip e a conta da coordenada (vk2_mipgen.h). A imagem em si é
 * comparada na GPU, com os shaders do jogo, por tools/gpu_passes. */
#include <stdio.h>

#include "check.h"
#include "../../runtime/src/gfx/vk2/vk2_mipgen.h"

static int near_(float a, float b) { return fabsf(a - b) < 1e-5f; }

int main(void)
{
    float uv[4];
    for (uint32_t w = 128; w; w >>= 1) {
        /* quad de tela cheia com o meio pixel do D3D9 embutido na uv: o pixel 0 lê o centro (0,5 / w) */
        const float hp = 0.5f / (float)w;
        const float q[4][4] = {{-1, 1, hp, hp}, {1, 1, 1 + hp, hp}, {-1, -1, hp, 1 + hp}, {1, -1, 1 + hp, 1 + hp}};
        CHECK(vk2_mip_quad(q, 4, w, w, uv));
        CHECK(near_(uv[0], hp) && near_(uv[1], 1.0f / (float)w) && near_(uv[2], hp) && near_(uv[3], 1.0f / (float)w));
        /* a mesma coisa com o meio pixel na posição (-1/w): a uv vai de 0 a 1 */
        const float o = 1.0f / (float)w;
        const float s[4][4] = {{-1 - o, 1 + o, 0, 0}, {1 - o, 1 + o, 1, 0}, {-1 - o, -1 + o, 0, 1}, {1 - o, -1 + o, 1, 1}};
        CHECK(vk2_mip_quad(s, 4, w, w, uv));
        CHECK(near_(uv[0], hp) && near_(uv[1], o) && near_(uv[2], hp) && near_(uv[3], o));
    }
    const float list[6][4] = {{-1, 1, 0, 0}, {1, 1, 1, 0}, {-1, -1, 0, 1}, {-1, -1, 0, 1}, {1, 1, 1, 0}, {1, -1, 1, 1}};
    CHECK(vk2_mip_quad(list, 6, 64, 32, uv));
    CHECK(near_(uv[1], 1.0f / 64) && near_(uv[3], 1.0f / 32));
    const float flip[4][4] = {{-1, 1, 0, 1}, {1, 1, 1, 1}, {-1, -1, 0, 0}, {1, -1, 1, 0}};   /* v invertido: vale, com passo negativo */
    CHECK(vk2_mip_quad(flip, 4, 16, 16, uv) && near_(uv[3], -1.0f / 16) && near_(uv[2], 1.0f));

    /* não é um nível inteiro, ou não é reto: fica no desenho normal */
    const float half[4][4] = {{-1, 1, 0, 0}, {0, 1, 1, 0}, {-1, -1, 0, 1}, {0, -1, 1, 1}};
    const float skew[4][4] = {{-1, 1, 0, 0}, {1, 1, 1, 0.2f}, {-1, -1, 0, 1}, {1, -1, 1, 1}};
    const float three[4][4] = {{-1, 1, 0, 0}, {1, 1, 1, 0}, {-1, -1, 0, 1}, {-1, -1, 0, 1}};
    const float rot[4][4] = {{0, 1, 0, 0}, {1, 0, 1, 0}, {-1, 0, 0, 1}, {0, -1, 1, 1}};
    const float nil[4][4] = {{0}};
    CHECK(!vk2_mip_quad(half, 4, 16, 16, uv));
    CHECK(!vk2_mip_quad(skew, 4, 16, 16, uv));
    CHECK(!vk2_mip_quad(three, 4, 16, 16, uv));
    CHECK(!vk2_mip_quad(rot, 4, 16, 16, uv));
    CHECK(!vk2_mip_quad(nil, 4, 16, 16, uv));
    CHECK(sizeof(vk2_mip_push) == 36);   /* igual ao bloco push_constant do shader */

    /* face +X de cubo, com o meio pixel do D3D9 na posição: o pixel (i, j) olha para o centro dele */
    for (uint32_t w = 128; w; w >>= 1) {
        const float o = 1.0f / (float)w;
        const float f[4][5] = {{-1 - o, 1 + o, 1, 1, 1}, {1 - o, 1 + o, 1, 1, -1}, {-1 - o, -1 + o, 1, -1, 1}, {1 - o, -1 + o, 1, -1, -1}};
        vk2_cube_push p;
        CHECK(vk2_cube_quad(f, 4, w, w, &p));
        CHECK(near_(p.d0[0], 1) && near_(p.d0[1], 1 - o) && near_(p.d0[2], 1 - o));
        CHECK(near_(p.dx[0], 0) && near_(p.dx[1], 0) && near_(p.dx[2], -2 * o));
        CHECK(near_(p.dy[0], 0) && near_(p.dy[1], -2 * o) && near_(p.dy[2], 0));
    }
    vk2_cube_push cp;
    const float bent[4][5] = {{-1, 1, 1, 1, 1}, {1, 1, 1, 1, -1}, {-1, -1, 1, -1, 1}, {1, -1, 1, -1, 1}};
    const float part[4][5] = {{-1, 1, 1, 1, 1}, {0, 1, 1, 1, -1}, {-1, -1, 1, -1, 1}, {0, -1, 1, -1, -1}};
    CHECK(!vk2_cube_quad(bent, 4, 16, 16, &cp) && !vk2_cube_quad(part, 4, 16, 16, &cp) && !vk2_cube_quad(part, 3, 16, 16, &cp));
    CHECK(sizeof(vk2_cube_push) == 92);

    /* estados que não mudam pixel passam; os que mudam ficam no desenho */
    const vk2_mip_state ok = {.cull = 1, .write = 15};
    vk2_mip_state t = ok;
    CHECK(vk2_mip_state_ok(&t, 64, 64));
    t.alpha_func = 8; t.scissor = 1; t.sc[2] = t.sc[3] = 64;
    CHECK(vk2_mip_state_ok(&t, 64, 64) && !vk2_mip_state_ok(&t, 128, 64));
    t.sc[0] = 1;
    CHECK(!vk2_mip_state_ok(&t, 64, 64));
    t = ok; t.alpha_func = 5; CHECK(!vk2_mip_state_ok(&t, 64, 64));
    t = ok; t.blend = 1; CHECK(!vk2_mip_state_ok(&t, 64, 64));
    t = ok; t.depth = 1; CHECK(!vk2_mip_state_ok(&t, 64, 64));
    t = ok; t.write = 7; CHECK(!vk2_mip_state_ok(&t, 64, 64));
    t = ok; t.cull = 3; CHECK(!vk2_mip_state_ok(&t, 64, 64));
    CHECK_DONE();
}
