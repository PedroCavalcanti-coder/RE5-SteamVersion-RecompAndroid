# hibrido2 — híbrido (CPU antiga) + recursos novos + menu de configurações

Branch `hibrido2`, worktree `work/hibrido2`. APK: `work/android/hibrido2.apk` (gerado por `work/hib2_build.sh`).

## O que é

- **Base:** `integracao-android` (release + otimizações + as cinco sessões: multiplayer, controles de toque, barra do
  launcher, drivers de GPU e FSR).
- **Lado de CPU do híbrido:** desfeito o que o release `7e0c841c` mudou em `perf_hint.c/.h`, `kernel32.c`,
  `kernel32_sync.c`, `thread.c` (só o trecho do release), `dsound.c`, `d3d9.c` (limitador de FPS do jogo, estatísticas e
  `present_leave`) e `d3d9_host.c`/`d3d9_bridge.h`. É o mesmo conjunto que o `hibrido-antigo-vk2` (no 7030: 67 fps contra
  41 do release). Foi feito aplicando ao contrário o `git diff 7e0c841c hibrido-antigo-vk2` sobre a integração.
  Conflitos resolvidos: `kernel32_sync.c` e `d3d9.c` ficam com a versão do híbrido (sem as esperas/estatísticas do
  release); `main.c` mantém o filtro que aceita `RE5VK_*` e `RE5VK2_*` no `re5_env.txt` (a integração precisa).
  `k_Sleep` perdeu só a chamada de estatística (`re5_k32_sleep_stat`), que não tem mais definição.
- **Não medido:** nenhum fps do `hibrido2` foi medido em aparelho. O 41→67 do híbrido é do 7030 com o `hibrido-antigo-vk2`,
  não deste APK.

## Menu de configurações (engrenagem do launcher)

A engrenagem abre `SettingsActivity` com todas as categorias:

| Categoria | Conteúdo |
|---|---|
| Gráficos | renderizador, resolução, qualidade, FSR, drivers (como antes) |
| Controles | **Tipo de controle na tela: Nenhum / Na tela (clássico) / Nativo**, opacidade, analógico, layout |
| Multiplayer | **LAN ligada/desligada**, **Bluetooth permitido ou não**, nome/bandeira/IPs/aparelho Bluetooth |
| Mods | **Adicionar mod (.zip/.rar)**, ligar/desligar com barra de progresso, prioridade, remover, backup |
| Processador | modo paralelo e threads |
| HUD | monitor na tela |
| Saves | backup, restaurar e apagar (`SteamCloud/21690`) |
| Idioma | idioma do app |
| Avançado | `re5_env.txt` e caches |

Vertical: a engrenagem abre a lista de categorias; escolher uma abre a página dela e voltar leva de novo à lista.
Horizontal: lista de categorias fixa à esquerda e as opções à direita. O launcher e as configurações giram
(`fullUser`, respeitam o travamento de rotação do aparelho); o launcher vira duas colunas na horizontal (capa e JOGAR à
esquerda, cartões à direita). O jogo continua só na horizontal.

Preferências novas (`re5_settings`): `touch_mode` ganhou o valor `off`; `lan_enabled` (padrão ligado) e
`lan_bluetooth` (padrão ligado). O `GameActivity` as converte em `RE5_NO_TOUCH=1`, `RE5_LAN_OFF=1` e `RE5_BT_OFF=1`.
O multiplayer saiu do launcher (o diálogo de nome/IPs continua, aberto por Configurações > Multiplayer).

### LAN desligada (runtime)

`RE5_LAN_OFF=1`: a subcamada LAN inicia normalmente, mas **não envia nada** (`send_relay`, `send_raw_udp`,
`send_broadcast` e o `SRV_HELLO` viram no-op): o jogador não aparece para ninguém e não procura sessões. Os sockets
ficam abertos (receber não custa nada). `RE5_BT_OFF=1` zera o alvo do Bluetooth antes de `re5_bt_start`.
Teste: `tests/test_lan_off.py` (`ctest -R lan_off`): host com `RE5_LAN_OFF=1` e cliente normal; o cliente não pode achar a sala.

## Mods: agora copiam para o jogo

Antes, os mods eram uma camada lida pelo runtime (`RE5_MODS`). Agora:

1. **Adicionar mod:** o jogador escolhe um `.zip`/`.rar`; o app extrai (barra de progresso), acha a pasta `nativePC_MT`
   (até duas pastas de profundidade; corrige a grafia `NativePC_MT`) e cria `mods/<nome>`. O mod nasce desligado.
2. **Ligar/desligar** (`ModInstaller`): copia os arquivos do mod para `nativePC_MT/` do jogo ou devolve os originais,
   **sempre com a barra de progresso** ("Passando os arquivos do mod para o jogo…").
3. **Backup:** antes de trocar um arquivo, o original vai para `mods_backup/orig/<caminho>` e fica guardado para sempre
   (só some junto com o jogo). Original que não existia fica anotado como "ausente" (desligar apaga o arquivo). O estado
   (`mods_backup/estado.json`) é gravado antes de o original ser trocado, para uma queda no meio não perder o backup, e
   cada cópia vai para um temporário e é renomeada.
4. **Prioridade:** dois mods com o mesmo arquivo: vale o mais alto na lista (▲/▼ reaplica). O nome do arquivo é achado
   sem diferenciar maiúsculas (mods do Windows).
5. **Remover mod:** desliga (devolve os originais), apaga a pasta do mod.
6. **JOGAR** passa antes qualquer mod ligado que ainda não está no jogo (por exemplo, ligado antes desta versão) e
   recusa abrir enquanto uma troca está em andamento. O `GameActivity` não define mais `RE5_MODS`.

Não testado em aparelho: o `ModInstaller` e a extração de mods (não há teste automático: depende do `Context` do Android).

## Textos

47 + 32 chaves novas em `scripts/android_i18n.py` (en, es, zh, ru, ja), `assets/i18n/*.json` regenerados; só acrescentou.

## Limites e pendências

- `app-hibrido2` não teve desempenho medido; `t1`, `t2` e `t3` (grupos de CPU do release) continuam sem medida no 7030.
- Layout horizontal e rotação não foram vistos em aparelho (só compilados).
- O toque nativo (C) continua sem desenho no vk2; por isso, com vk2, "Nativo" usa os controles da tela.
- `RE5_LAN_OFF` não fecha os sockets (só silencia a saída).
