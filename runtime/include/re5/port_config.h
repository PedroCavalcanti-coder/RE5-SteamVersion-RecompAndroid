/*
 * port_config.h - re5_port.ini: configuração do port que os menus do jogo e o launcher dividem
 * (docs/PLANO_OPCOES_NO_MENU_DO_JOGO.md, fase 1).
 *
 * Formato INI simples: [secao] e chave=valor. As seções que viram ambiente são graphics, fsr, cpu e net;
 * [menu] guarda o estado das opções do menu do jogo (re5/menu_ext.h) e não vai para o ambiente. Fora da
 * seção fsr, a chave é o nome da variável de ambiente que o runtime já lê (RE5_FPS_CAP,
 * RE5VK2_LATENCY, RE5_LAN_OFF...), então aplicar o arquivo é exportar as chaves para o ambiente.
 * Precedência: variável de ambiente RE5_* já definida > re5_port.ini > padrão do runtime.
 * Em [fsr], a chave preset (off|quality|balanced|performance) vira RE5VK2_FSR, _SCALE e _FILL.
 * O host (runtime/src/host/main.c) lê <pasta do jogo>/re5_port.ini, ou RE5_PORT_FILE, antes do
 * re5_env.txt: o que o jogador escolheu no menu vale mais que o re5_env.txt do launcher.
 * A gravação é atômica (.tmp + rename). config.ini e re5_lan.ini continuam como estão.
 */
#ifndef RE5_PORT_CONFIG_H
#define RE5_PORT_CONFIG_H

#include <stddef.h>

typedef struct {
    int on;        /* RE5VK2_FSR */
    float scale;   /* RE5VK2_FSR_SCALE: fração da altura da saída; 0 = não definir (usa a resolução) */
    int fill;      /* RE5VK2_FSR_FILL */
} re5_port_fsr_preset;

/* Lê o arquivo para a tabela do processo (substitui o conteúdo anterior).
 * 0 = lido; -1 = não existe ou ilegível (a tabela fica vazia, não é erro). */
int re5_port_load(const char *path);

/* Valor de [secao] chave, ou NULL. Não olha o ambiente. */
const char *re5_port_get(const char *section, const char *key);
int re5_port_get_int(const char *section, const char *key, int def);

/* Define em memória (cria a seção/chave se faltar). value NULL apaga a chave. 0 = ok. */
int re5_port_set(const char *section, const char *key, const char *value);

/* Grava a tabela no caminho do último re5_port_load (ou em path, se não NULL), atomicamente.
 * 0 = ok; -1 = falhou (o arquivo antigo fica intacto). */
int re5_port_save(const char *path);

/* Exporta para o ambiente as chaves que o ambiente ainda não tem (a precedência acima).
 * Devolve quantas variáveis definiu. */
int re5_port_apply_env(void);
/* A seção vira variável de ambiente nesta plataforma? No Android só [net]. */
int re5_port_section_applies(const char *section);

/* Um dos 4 presets: "off", "quality" (0,67), "balanced" (0,59), "performance" (0,50), todos
 * com fill=1. 0 = achou; -1 = nome desconhecido (out intacto). */
int re5_port_fsr_preset_by_name(const char *name, re5_port_fsr_preset *out);

/* Esvazia a tabela. */
void re5_port_reset(void);

#endif /* RE5_PORT_CONFIG_H */
