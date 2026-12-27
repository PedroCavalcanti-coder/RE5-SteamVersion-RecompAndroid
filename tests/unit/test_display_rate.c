/* display_rate.h e android_sysmenu.h: taxas do aparelho, RefreshRate do config.ini e linhas do menu. */
#include "check.h"
#include "re5/android_sysmenu.h"
#include "re5/display_rate.h"

int main(void)
{
    int r[RE5_MAX_RATES];
    CHECK(re5_parse_rates("60,90,120", r) == 3 && r[0] == 60 && r[1] == 90 && r[2] == 120);
    CHECK(re5_parse_rates("60,60,120", r) == 2 && r[1] == 120);
    CHECK(re5_parse_rates("", r) == 1 && r[0] == 60);
    CHECK(re5_parse_rates("x", r) == 1 && r[0] == 60);
    CHECK(re5_parse_rates("9999,144", r) == 1 && r[0] == 144);
    CHECK(re5_parse_hz("120Hz") == 120 && re5_parse_hz("60") == 60 && re5_parse_hz("abc") == 0 && re5_parse_hz(NULL) == 0);
    /* todas as linhas do jogo aparecem uma vez, menos o FullScreen */
    unsigned seen = 0;
    for (int v = 0; v < RE5_SYSMENU_ITEMS; v++) seen |= 1u << re5_sysmenu_item(v);
    CHECK(seen == (0x7FFu & ~(1u << RE5_SYSMENU_FULLSCREEN)));
    CHECK_DONE();
}
