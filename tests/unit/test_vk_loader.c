/*
 * test_vk_loader.c - testes unitários do parser/formatador de driver Vulkan customizado.
 */
#include <string.h>

#include "check.h"
#include "re5/vk_loader.h"
#include "re5/runtime.h"

/* O runtime pede a tabela do código traduzido na ligação; este teste não usa nenhuma função dela. */
const re5_func_entry re5_lifted_table[1];
const uint32_t re5_lifted_count = 0;

int main(void)
{
    char buf[16];
    re5_vk_driver_cfg cfg;

    /* 1. Barra final adicionada e idempotente (inclusive barra invertida). */
    CHECK(re5_vk_format_dir_slash(buf, sizeof buf, "/data/turnip") == 0);
    CHECK(strcmp(buf, "/data/turnip/") == 0);

    CHECK(re5_vk_format_dir_slash(buf, sizeof buf, "/data/turnip/") == 0);
    CHECK(strcmp(buf, "/data/turnip/") == 0);

    CHECK(re5_vk_format_dir_slash(buf, sizeof buf, "C:\\drv\\") == 0);
    CHECK(strcmp(buf, "C:\\drv\\") == 0);

    /* 2. Entradas inválidas e overflow no buffer de destino. */
    CHECK(re5_vk_format_dir_slash(NULL, sizeof buf, "/a") == -1);
    CHECK(re5_vk_format_dir_slash(buf, 1, "/a") == -1);
    CHECK(re5_vk_format_dir_slash(buf, sizeof buf, NULL) == -1);
    CHECK(buf[0] == '\0');
    CHECK(re5_vk_format_dir_slash(buf, sizeof buf, "") == -1);
    CHECK(buf[0] == '\0');
    /* "1234" -> "1234/" precisa de 6 bytes; cap=5 deve falhar com segurança. */
    CHECK(re5_vk_format_dir_slash(buf, 5, "1234") == -1);
    CHECK(re5_vk_format_dir_slash(buf, 6, "1234") == 0);
    CHECK(strcmp(buf, "1234/") == 0);

    /* 3. Configuração completa válida + modo turbo + redirect/tmp normalizados. */
    re5_vk_parse_driver_env("/data/user/0/com.re5/files/gpu_drivers/turnip",
                            "libvulkan_freedreno.so",
                            "/data/app/com.re5/lib/arm64",
                            "/data/user/0/com.re5/cache/drv_tmp",
                            "/sdcard/redirect",
                            "1", &cfg);
    CHECK(cfg.custom_requested == 1);
    CHECK(cfg.turbo == 1);
    CHECK(strcmp(cfg.driver_dir, "/data/user/0/com.re5/files/gpu_drivers/turnip/") == 0);
    CHECK(strcmp(cfg.driver_lib, "libvulkan_freedreno.so") == 0);
    CHECK(strcmp(cfg.hook_dir, "/data/app/com.re5/lib/arm64") == 0);
    CHECK(strcmp(cfg.tmp_dir, "/data/user/0/com.re5/cache/drv_tmp/") == 0);
    CHECK(strcmp(cfg.redirect_dir, "/sdcard/redirect/") == 0);

    /* 4. Campos ausentes não ativam driver customizado; turbo independe de driver customizado. */
    re5_vk_parse_driver_env(NULL, "libvulkan.so", "/hooks", NULL, NULL, "1", &cfg);
    CHECK(cfg.custom_requested == 0);
    CHECK(cfg.turbo == 1);

    re5_vk_parse_driver_env("/drv", NULL, "/hooks", NULL, NULL, "0", &cfg);
    CHECK(cfg.custom_requested == 0);
    CHECK(cfg.turbo == 0);

    re5_vk_parse_driver_env("/drv", "libvulkan.so", "", NULL, NULL, NULL, &cfg);
    CHECK(cfg.custom_requested == 0);
    CHECK(cfg.turbo == 0);

    /* 5. Path traversal ou subdiretório no nome da biblioteca é rejeitado. */
    re5_vk_parse_driver_env("/drv", "sub/libvulkan.so", "/hooks", NULL, NULL, NULL, &cfg);
    CHECK(cfg.custom_requested == 0);
    re5_vk_parse_driver_env("/drv", "..\\libvulkan.so", "/hooks", NULL, NULL, NULL, &cfg);
    CHECK(cfg.custom_requested == 0);

    /* 6. Overflow de path longo rejeita sem ativar. */
    char long_path[600];
    memset(long_path, 'a', sizeof(long_path) - 1);
    long_path[sizeof(long_path) - 1] = '\0';
    re5_vk_parse_driver_env(long_path, "libvulkan_freedreno.so", "/hooks", NULL, NULL, NULL, &cfg);
    CHECK(cfg.custom_requested == 0);

    /* 7. Últimos componentes do caminho (usado para achar o driver em /proc/self/maps). */
    CHECK(strcmp(re5_vk_path_tail("/data/user/0/p/files/gpu_drivers/turnip/vulkan.ad07.so", 3),
                 "gpu_drivers/turnip/vulkan.ad07.so") == 0);
    CHECK(strcmp(re5_vk_path_tail("/a/b.so", 3), "/a/b.so") == 0);      /* menos componentes que o pedido: tudo */
    CHECK(strcmp(re5_vk_path_tail("/x/y/z/", 2), "y/z/") == 0);         /* barra final não conta como componente */
    CHECK(re5_vk_path_tail(NULL, 3) == NULL);

    /* 8. /proc/self/maps: o driver customizado tem de aparecer como componente inteiro. */
    {
        const char *maps =
            "7f10000000-7f10100000 r-xp 00000000 fd:0b 123 /vendor/lib64/hw/vulkan.adreno.so\n"
            "7f20000000-7f20800000 r-xp 00000000 fd:0b 456 /data/data/com.re5/files/gpu_drivers/turnip/vulkan.ad07.so\n"
            "7f30000000-7f30001000 rw-p 00000000 00:00 0 [anon:libc_malloc]\n";
        CHECK(re5_vk_maps_has_path(maps, "gpu_drivers/turnip/vulkan.ad07.so") == 1);
        CHECK(re5_vk_maps_has_path(maps, "gpu_drivers/turnip/vulkan.ad0") == 0);        /* prefixo não vale */
        CHECK(re5_vk_maps_has_path(maps, "gpu_drivers/outro/vulkan.ad07.so") == 0);
        CHECK(re5_vk_maps_has_path(maps, "turnip/vulkan.ad07.so") == 1);                /* começa em componente */
        CHECK(re5_vk_maps_has_path(maps, "urnip/vulkan.ad07.so") == 0);                 /* meio de componente não */
        /* Pacote que usa o mesmo nome do driver do sistema: só o diretório do app o distingue. */
        CHECK(re5_vk_maps_has_path(maps, "gpu_drivers/qcom/vulkan.adreno.so") == 0);
        CHECK(re5_vk_maps_has_path(maps, "vulkan.adreno.so") == 1);                     /* (sozinho é ambíguo: por isso são 3) */
        CHECK(re5_vk_maps_has_path(maps, "") == 0);
        CHECK(re5_vk_maps_has_path(NULL, "x") == 0);
        CHECK(re5_vk_maps_has_path("a /p/q.so (deleted)\n", "p/q.so") == 1);
    }

    /* 9. Arquivo de status lido pelo app: uma linha chave=valor por campo, sem quebras injetadas. */
    {
        char out[512];
        re5_vk_status st = {"custom", "", "/d/gpu_drivers/t/v.so", "Turnip Adreno (TM) 740", (1u << 22) | (3u << 12) | 274u};
        CHECK(re5_vk_status_format(out, sizeof out, &st) > 0);
        CHECK(strcmp(out, "state=custom\nreason=\ndriver=/d/gpu_drivers/t/v.so\n"
                          "device=Turnip Adreno (TM) 740\napi=1.3.274\n") == 0);

        re5_vk_status st2 = {"fallback", "not_mapped", "/d/x\nstate=custom", "gpu=\r\nx", 0};
        CHECK(re5_vk_status_format(out, sizeof out, &st2) > 0);
        CHECK(strstr(out, "state=custom") == NULL);                                      /* nada de "state=" injetado */
        CHECK(strstr(out, "driver=/d/x state custom\n") != NULL);
        CHECK(strstr(out, "device=gpu   x\n") != NULL);
        CHECK(strstr(out, "api=\n") != NULL);

        char tiny[16];
        CHECK(re5_vk_status_format(tiny, sizeof tiny, &st) == -1);                      /* não coube: erro, sem estouro */
        CHECK(re5_vk_status_format(out, sizeof out, NULL) == -1);
    }

    CHECK_DONE();
}
