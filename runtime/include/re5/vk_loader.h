/*
 * vk_loader.h - carregamento centralizado do driver Vulkan (sistema ou AdrenoTools).
 */
#ifndef RE5_VK_LOADER_H
#define RE5_VK_LOADER_H

#include <stddef.h>
#include <stdint.h>

typedef struct re5_vk_driver_cfg {
    int  custom_requested;
    int  turbo;
    char driver_dir[512];
    char driver_lib[128];
    char hook_dir[512];
    char tmp_dir[512];
    char redirect_dir[512];
} re5_vk_driver_cfg;

/* Copia src para dst garantindo '/' final para concatenação segura no adrenotools.
 * Retorna 0 em sucesso, -1 se vazio/nulo ou maior que cap. */
int re5_vk_format_dir_slash(char *dst, size_t cap, const char *src);

/* Valida e normaliza as variáveis de ambiente de driver customizado e modo Turbo GPU. */
void re5_vk_parse_driver_env(const char *driver_path, const char *driver_lib,
                             const char *hook_dir, const char *tmp_dir,
                             const char *redirect_dir, const char *turbo,
                             re5_vk_driver_cfg *out);

/* ---- Resultado do carregamento do driver customizado ----------------------------------------
 * O app (Java) passa RE5VK_DRIVER_STATUS=<arquivo>; o carregador grava ali, em linhas chave=valor,
 * o que aconteceu, para a tela de Configurações mostrar e para o app saber se o jogo caiu no meio
 * do carregamento. state: "loading" (tentando), "custom" (driver customizado confirmado em uso),
 * "fallback" (voltou ao driver do sistema; reason diz por quê). Códigos de reason (o app os traduz):
 *   env_invalid, hooks_missing, driver_missing, open_failed, no_gipa, not_mapped, probe_failed,
 *   no_device, api_too_old, no_adrenotools. */
typedef struct re5_vk_status {
    const char *state;
    const char *reason;     /* só com state "fallback"; NULL/"" nos outros */
    const char *driver;     /* caminho do driver pedido (sem quebras de linha) */
    const char *device;     /* VkPhysicalDeviceProperties.deviceName do driver em uso */
    uint32_t    api;        /* VkPhysicalDeviceProperties.apiVersion (0 = desconhecido) */
} re5_vk_status;

/* Formata o conteúdo do arquivo de status em dst. Devolve o tamanho, ou -1 se não coube.
 * Quebras de linha e '=' dos textos viram espaços (o formato é uma linha por chave). */
int re5_vk_status_format(char *dst, size_t cap, const re5_vk_status *st);

/* Aponta para os últimos n componentes de path ("/a/b/c/d.so", 3 -> "b/c/d.so"); path inteiro se tiver menos. */
const char *re5_vk_path_tail(const char *path, int n);

/* 1 se alguma linha do texto de /proc/self/maps termina no caminho `tail` (componente inteiro).
 * É assim que se confirma que o driver customizado foi mesmo mapeado: o adrenotools, quando
 * não consegue carregá-lo, cai em silêncio no driver do sistema e devolve um libvulkan válido. */
int re5_vk_maps_has_path(const char *maps, const char *tail);

/* Devolve PFN_vkGetInstanceProcAddr do driver Vulkan ativo (sistema ou customizado). */
void *re5_vk_get_instance_proc_addr(void);

/* 1 se o driver ativo foi carregado por libadrenotools como driver customizado. */
int re5_vk_is_custom_driver(void);

#endif /* RE5_VK_LOADER_H */
