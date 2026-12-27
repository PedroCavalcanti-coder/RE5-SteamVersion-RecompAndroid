/* re5_port.ini (re5/port_config.h): leitura, gravação atômica, precedência do ambiente e presets. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "re5/port_config.h"
#include "re5/runtime.h"

const re5_func_entry re5_lifted_table[1] = {{0u, 0}};
const uint32_t re5_lifted_count = 0;

static void put(const char *k, const char *v)
{
#if defined(_WIN32)
    _putenv_s(k, v);
#else
    setenv(k, v, 1);
#endif
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "test_port_config.ini";

    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f) return 1;
    fputs("# comentário\n[graphics]\nRE5_FPS_CAP = 60\nRE5VK2_LATENCY=3\n\n[fsr]\npreset=quality\n"
          "[net]\nRE5_LAN_OFF=1\nsem_igual\n", f);
    fclose(f);

    CHECK(re5_port_load(path) == 0);
    CHECK(!strcmp(re5_port_get("graphics", "RE5_FPS_CAP"), "60"));   /* espaços em volta cortados */
    CHECK_EQ_U32(re5_port_get_int("graphics", "RE5VK2_LATENCY", 2), 3);
    CHECK_EQ_U32(re5_port_get_int("graphics", "NAO_EXISTE", 7), 7);
    CHECK(re5_port_get("cpu", "RE5_FPS_CAP") == NULL);               /* seção errada */

    /* o ambiente vence o arquivo; o resto é exportado */
    put("RE5_FPS_CAP", "30");
#if !defined(_WIN32)
    unsetenv("RE5VK2_LATENCY");
    unsetenv("RE5VK2_FSR");
    unsetenv("RE5VK2_FSR_SCALE");
    unsetenv("RE5VK2_FSR_FILL");
    unsetenv("RE5_LAN_OFF");
#endif
    int n = re5_port_apply_env();
    CHECK(n >= 5);
    CHECK(!strcmp(getenv("RE5_FPS_CAP"), "30"));
    CHECK(!strcmp(getenv("RE5VK2_LATENCY"), "3"));
    CHECK(!strcmp(getenv("RE5VK2_FSR"), "1"));
    CHECK(!strcmp(getenv("RE5VK2_FSR_SCALE"), "0.67"));
    CHECK(!strcmp(getenv("RE5VK2_FSR_FILL"), "1"));
    CHECK(!strcmp(getenv("RE5_LAN_OFF"), "1"));

    /* gravar, reler e conferir; o .tmp não sobra */
    CHECK(re5_port_set("graphics", "RE5_FPS_CAP", "120") == 0);
    CHECK(re5_port_set("fsr", "preset", "performance") == 0);
    CHECK(re5_port_set("net", "RE5_LAN_OFF", NULL) == 0);
    CHECK(re5_port_save(NULL) == 0);
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *t = fopen(tmp, "rb");
    CHECK(t == NULL);
    if (t) fclose(t);
    re5_port_reset();
    CHECK(re5_port_get("graphics", "RE5_FPS_CAP") == NULL);
    CHECK(re5_port_load(path) == 0);
    CHECK(!strcmp(re5_port_get("graphics", "RE5_FPS_CAP"), "120"));
    CHECK(!strcmp(re5_port_get("fsr", "preset"), "performance"));
    CHECK(re5_port_get("net", "RE5_LAN_OFF") == NULL);
    CHECK_EQ_U32(re5_port_get_int("graphics", "RE5VK2_LATENCY", 0), 3);

    /* presets */
    re5_port_fsr_preset p;
    CHECK(re5_port_fsr_preset_by_name("off", &p) == 0 && p.on == 0);
    CHECK(re5_port_fsr_preset_by_name("balanced", &p) == 0 && p.on == 1 && p.scale > 0.589f && p.scale < 0.591f);
    CHECK(re5_port_fsr_preset_by_name("performance", &p) == 0 && p.scale == 0.5f && p.fill == 1);
    CHECK(re5_port_fsr_preset_by_name("ultra", &p) == -1);

    /* arquivo ausente: tabela vazia, não é erro de uso */
    CHECK(re5_port_load("nao_existe_re5_port.ini") == -1);
    CHECK(re5_port_get("graphics", "RE5_FPS_CAP") == NULL);

    remove(path);
    CHECK_DONE();
}
