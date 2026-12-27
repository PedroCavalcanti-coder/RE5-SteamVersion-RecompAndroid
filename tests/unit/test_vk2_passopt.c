/* test_vk2_passopt.c - contas da economia de passes do vk2 (runtime/src/gfx/vk2/vk2_passopt.h). */
#include "check.h"
#include "../../runtime/src/gfx/vk2/vk2_passopt.h"

int main(void)
{
    int a, b, c;   /* só os endereços importam */

    /* pares: aprende uma vez; a chave é (rt, sub-recurso, profundidade) */
    static vk2_late_tab t;
    CHECK_EQ_U32(vk2_late_learn(&t, 1, 0, 9, &a), 1);
    CHECK_EQ_U32(vk2_late_learn(&t, 1, 0, 9, &a), 0);
    CHECK_EQ_U32(vk2_late_learn(&t, 1, 0, 9, &b), 1);
    CHECK_EQ_U32(vk2_late_learn(&t, 1, 1, 9, &c), 1);   /* outro nível do mesmo alvo */
    uint32_t it = 0;
    CHECK(vk2_late_next(&t, &it, 1, 0, 9) == &a);
    CHECK(vk2_late_next(&t, &it, 1, 0, 9) == &b);
    CHECK(vk2_late_next(&t, &it, 1, 0, 9) == NULL);
    it = 0;
    CHECK(vk2_late_next(&t, &it, 1, 0, 0) == NULL);     /* mesma cor sem profundidade: outro passe */
    vk2_late_forget(&t, &a);
    it = 0;
    CHECK(vk2_late_next(&t, &it, 1, 0, 9) == &b);
    CHECK(vk2_late_next(&t, &it, 1, 0, 9) == NULL);
    /* cheia: reaproveita, nunca passa do limite */
    for (uint32_t i = 0; i < 3 * VK2_LATE_MAX; i++) vk2_late_learn(&t, 100 + i, 0, 0, &a);
    CHECK_EQ_U32(t.n, VK2_LATE_MAX);
    it = 0;
    CHECK(vk2_late_next(&t, &it, 100 + 3 * VK2_LATE_MAX - 1, 0, 0) == &a);
    vk2_late_forget(&t, &a);
    CHECK_EQ_U32(t.n, 0);

    /* Clears: cor e profundidade separadas; o mais novo vence só nos aspectos dele */
    static vk2_park_tab p;
    vk2_parked z = {.im = &a, .layer = 2, .level = 1, .asp = VK2_PARK_DEPTH | VK2_PARK_STENCIL, .z = 1.0f, .stencil = 7}, o;
    CHECK_EQ_U32(vk2_park_put(&p, &z), 0);
    z.asp = VK2_PARK_DEPTH;
    z.z = 0.25f;
    z.stencil = 99;   /* não limpa o stencil: ignorado */
    CHECK_EQ_U32(vk2_park_put(&p, &z), 1);
    CHECK_EQ_U32(p.n, 1);
    CHECK(!vk2_park_take(&p, &a, 2, 0, &o));
    CHECK(!vk2_park_take(&p, &b, 2, 1, &o));
    CHECK(vk2_park_take(&p, &a, 2, 1, &o));
    CHECK_EQ_U32(o.asp, VK2_PARK_DEPTH | VK2_PARK_STENCIL);
    CHECK_EQ_U32(o.stencil, 7);
    CHECK(o.z == 0.25f);
    CHECK_EQ_U32(p.n, 0);

    /* intervalo de sub-recursos: só o que está dentro, inclusive abaixo do começo (sem dar a volta) */
    for (uint32_t ly = 0; ly < 3; ly++) {
        vk2_parked q = {.im = &a, .layer = ly, .level = 1, .asp = VK2_PARK_COLOR};
        CHECK_EQ_U32(vk2_park_put(&p, &q), 0);
    }
    CHECK(!vk2_park_take_range(&p, &b, 0, 6, 0, 8, &o));
    CHECK(!vk2_park_take_range(&p, &a, 0, 6, 2, 8, &o));
    CHECK(vk2_park_take_range(&p, &a, 1, 1, 0, 8, &o));
    CHECK_EQ_U32(o.layer, 1);
    CHECK(!vk2_park_take_range(&p, &a, 1, 1, 0, 8, &o));
    CHECK(vk2_park_find(&p, &a, 0, 1) != NULL);
    CHECK(vk2_park_find(&p, &a, 2, 1) != NULL);

    /* cheia: recusa em vez de perder um Clear */
    vk2_park_forget(&p, &a);
    CHECK_EQ_U32(p.n, 0);
    for (uint32_t i = 0; i < VK2_PARK_MAX; i++) {
        vk2_parked q = {.im = &b, .level = i, .asp = VK2_PARK_COLOR};
        CHECK_EQ_U32(vk2_park_put(&p, &q), 0);
    }
    vk2_parked q = {.im = &c, .asp = VK2_PARK_COLOR};
    CHECK(vk2_park_put(&p, &q) == -1);
    CHECK(vk2_park_find(&p, &c, 0, 0) == NULL);
    CHECK_DONE();
}
