/* test_game_clock.c - teto de fps e velocidade do jogo (game_clock.h). */
#include <stdio.h>

#include "check.h"
#include "re5/game_clock.h"

static double run(double fps, double speed, float scale)
{
    re5_game_speed s = {0};
    double r = 0;
    for (int i = 1; i <= 100000; i++)
        if (re5_game_speed_frame(&s, (uint64_t)(1e9 + i * 1e9 / fps), 30.0f, (float)(30.0 / fps * speed) * scale, scale, 10000000000ull, &r)) return r;
    return -1;
}

int main(void)
{
    /* cada volta à opção variável regrava 120; 30 e 60 são escolha do jogador */
    CHECK(re5_game_cap_fix(120.0f, 100000.0f) == 100000.0f && re5_game_cap_fix(100000.0f, 100000.0f) == 0.0f);
    CHECK(re5_game_cap_fix(30.0f, 100000.0f) == 0.0f && re5_game_cap_fix(60.0f, 100000.0f) == 0.0f && re5_game_cap_fix(120.0f, 120.0f) == 0.0f);
    const double f[3] = {30, 61, 120};
    for (int i = 0; i < 3; i++) {
        double a = run(f[i], 1.0, 1.0f), b = run(f[i], 2.0, 1.0f), c = run(f[i], 1.0, 0.25f);
        CHECK(a > 0.99 && a < 1.01);
        CHECK(b > 1.98 && b < 2.02);
        CHECK(c > 0.99 && c < 1.01);   /* câmera lenta do jogo não conta como lentidão */
    }
    CHECK_DONE();
}
