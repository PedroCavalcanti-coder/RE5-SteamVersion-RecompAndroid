# Integração do multiplayer na base `integracao-android`

Branch: `claude/mp-integracao-10543f` (parte de `integracao-android`, commit `37337f06`).
Projeto do multiplayer: [`PLANO_MULTIPLAYER_LAN.md`](PLANO_MULTIPLAYER_LAN.md).

## 1. O que foi trazido

**Nada precisou ser mesclado:** a `feat/lan-sessao` (commit `1a5a4084`, 2 commits à frente do `android`) já estava
inteira na `integracao-android`, pois o commit `37337f06` ("wip") levou a árvore de trabalho junto. Conferido arquivo por
arquivo com `git diff integracao-android feat/lan-sessao -- <arquivo>`: saída vazia (idênticos) em

`AndroidManifest.xml`, `BtLink.java`, `PLANO_MULTIPLAYER_LAN.md`, `bt_link.h`, `lan_menu.h`, `steam_lan.h`, `vk2_dev.c`
(HUD de co-op com `re5_lan_hud_rects`), `bt_link.c`, `lan_menu.c`, `steam_lan.c`, `servidor_re5.bat`,
`tools/re5_server/re5_server.c`, `tests/test_lan_{bt,coop,relay}.py`.

Os arquivos que diferem entre as duas branches (`CMakeLists.txt`, `GameActivity.java`, `runtime/CMakeLists.txt`,
`d3d9.c`, `tests/CMakeLists.txt`, `STATUS.md`, `RELEASE_VK2.md`) diferem porque **a base tem mais** (toque nativo,
mods, pacote do PC, `-Bsymbolic`, cache de objetos do D3D9, IMMEDIATE como padrão etc.), não porque falte multiplayer.
Um `merge` da `feat/lan-sessao` só desfaria o trabalho da base; por isso não foi feito. As outras duas branches
(`feat/multiplayer-lan`, `claude/lan-multiplayer-notifications-ids-gv4a9q`) não têm nada de multiplayer que falte.

Tudo o que o multiplayer usa e que já estava na base, conferido: o limite de 60 fps no co-op (`RE5_COOP_FPS`, em
`frame_cap` do `d3d9.c`), o HUD no vk2 (`vk2_dev.c` chama `re5_lan_hud_rects`), `re5_lan_menu_draw` no Present do
D3D9, o `MulticastLock` e o `WifiLock` de baixa latência na `GameActivity`, os métodos `bt*` e `showNotice` da
`GameActivity`, o card "Multiplayer cooperativo (LAN)" no launcher.

### O que foi corrigido nesta branch (achados na revisão)

1. **Crash no Windows/PC antes da Steam inicializar** (`runtime/src/win32/steam_lan.c`). Dezenas de funções públicas
   (`steam_lan_get_pending`, `coop_active`, `get_status`, `get_local_country`, ...) travavam o `g_mu`, que só era
   inicializado em `steam_lan_init`. O menu LAN (evento de tecla), o HUD e o limitador de quadros as chamam antes.
   No Linux/Android um `pthread_mutex_t` zerado funciona por acaso; no Windows um `CRITICAL_SECTION` zerado derruba o
   processo. Efeito medido: `user32`, `d3d9`, `d3d9_query_lag`, `d3d9_host` e `dinput8` davam SEGFAULT no `ctest`
   (e o jogo cairia no PC no primeiro evento de janela). Agora o mutex nasce na primeira chamada (`lan_mu_ready`,
   idempotente e seguro entre threads). Teste de regressão: o começo do `main` de `tests/unit/test_steam_lan.c`.
2. **Host no Android não conseguia aprovar quem pede para entrar.** O painel "fulano quer entrar" (aceitar/recusar) é
   desenhado, mas `re5_lan_menu_event` não é chamado no Android (`#if !defined(__ANDROID__)` em `user32.c`) e o toque
   é tomado antes pelos controles nativos (`re5_touch_ui_event`). Nova função `re5_lan_menu_pending_event`
   (`lan_menu.c`/`lan_menu.h`), chamada **antes** do toque em `re5_user32_handle_event`: só age quando há um pedido
   pendente na tela e o toque cai num dos dois botões (ou F10/F11 num teclado). O menu de perfil (F12/3 dedos)
   continua só no PC. Teste: `test_lan_menu` (sem pedido, a função não pega nada).
3. **O launcher apagava `servidor=`, `bluetooth=` e `maq=` do `re5_lan.ini`.** Salvar o diálogo "Multiplayer (LAN)"
   regravava o arquivo só com `nome/pais/hosts/id`. Agora preserva tudo e o diálogo ganhou os campos
   **Servidor de retransmissão** (`IP:porta`, validado) e **Bluetooth** (`host` ou nome do aparelho pareado); o card
   mostra "Servidor / Bluetooth". Antes só dava para ligá-los editando `re5_env.txt` à mão.
4. Traduções novas (12 chaves) em `assets/i18n/{en,es,ja,ru,zh}.json` e em `scripts/android_i18n.py`.

## 2. Verificação feita

Configuração sem código gerado (stub), PC Windows (MinGW, GCC), `build/mp-tests` (ignorado pelo git):

```
cmake -S . -B build/mp-tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DRE5_GENERATED_DIR= -DRE5_DXVK_DIR=<build/dxvk> ...
cmake --build build/mp-tests -j 8
ctest --timeout 60          # em série
```

- **`ctest`: 46/46 verdes em série** (2 pulados, `difftest_cpu` e `difftest_override`: precisam do código gerado).
  Os do multiplayer: `steam_lan`, `steam_lan_identity`, `lan_menu`, `lan_coop`, `lan_relay` (servidor), `lan_bt`
  (enlace por TCP de loopback) e `python_pipeline`. Antes das correções eram 41/46.
- Com `-j 6`/`-j 8` aparece, em algumas rodadas, **uma** falha aleatória (`dinput8`, `overrides`, `wmvcore`; muda a cada
  rodada, passa isolada e em série): "acesso inválido no guest 0x400" ao mapear o espaço do guest. Não tem relação com o
  multiplayer; não investigado. Rode `ctest` sem `-j` no Windows.
- **Android:** compilado só `-fsyntax-only` com o clang do NDK r27 (Unity) os arquivos `steam_lan.c`, `lan_menu.c`,
  `bt_link.c` e `user32.c`: sem erros. `javac` sobre todo o `android/app/src/main/java` com o `android.jar`: os únicos
  erros são `R` e `androidx.documentfile` (não existem fora do Gradle); nenhum nas linhas alteradas. **Não** foi gerado
  APK nem compilado o código gerado.

## 3. Como testar entre 2 aparelhos

Pré-requisito: o mesmo APK (ou o APK e o PC) com o jogo instalado e abrindo normalmente.

### 3.1 Wi-Fi (padrão)

1. Os dois na **mesma rede Wi-Fi** (ou um no hotspot do outro). Rede com "isolamento de clientes" não serve: use 3.2.
2. No launcher de cada aparelho: card **Multiplayer cooperativo (LAN)** > **Editar multiplayer**. Dê um **nome** diferente a
   cada um (e a bandeira, se quiser). O **ID** de 6 dígitos é gerado sozinho e aparece no card (`Nome #123456`).
   Se a busca não achar a sala, ponha em "Procurar sessão nestes IPs" o IP do host (o card "IP deste aparelho" mostra
   o do host). Salvar vale na **próxima vez que o jogo abrir**.
3. **Host (aparelho A):** abra o jogo > menu principal do RE5: Multiplayer (rede local) > criar sala (capítulo e
   dificuldade como no original).
4. **Cliente (aparelho B):** Multiplayer > procurar/entrar. A sala do A aparece com o nome e o ID do host.
5. O B pede para entrar: no **A** aparece no HUD o painel "*Nome #ID* quer entrar" com **Aceitar / Recusar**. Toque em
   **Aceitar** (teclado: F10 aceita, F11 recusa). Sem resposta, o pedido expira (o B vê erro de entrada).
6. Escolham Chris e Sheva e comecem. O **ping** de cada um aparece no canto da tela; avisos (entrou, saiu, falhou) viram
   um painel no HUD (vk2) ou um toast (Android).
7. Teste de queda: feche o app de um; em ~15 s o outro recebe "desconectou" (não trava esperando para sempre).

Aprovação automática (só para teste, sem tocar no painel): `RE5_LAN_AUTO_ACCEPT=1` no `re5_env.txt` do host.
No PC o mesmo menu de perfil abre com **F12** ou três dedos.

### 3.2 Servidor de retransmissão (redes diferentes / Wi-Fi com isolamento)

1. Num PC alcançável pelos dois: `servidor_re5.bat [porta]` (padrão **UDP 27040**; precisa do `re5_server.exe` compilado:
   `cmake --build <pasta do build> --target re5_server`). Ele lista os IPs do PC.
2. Em **cada** aparelho: launcher > Editar multiplayer > **Servidor de retransmissão** = `IP:27040`. (Ou
   `RE5_LAN_SERVER=IP:PORTA` no `re5_env.txt`; `RE5_LAN_RELAY_ONLY=1` desliga o broadcast.)
3. Siga o 3.1 a partir do passo 3. Só essa porta UDP precisa estar alcançável (abra-a no firewall do PC).

### 3.3 Bluetooth (sem Wi-Fi nem internet)

1. **Pareie** os dois aparelhos antes, nas configurações do Android (ou do Windows).
2. Launcher > Editar multiplayer > **Bluetooth**: no aparelho que **cria a sala** escreva `host`; no outro, o nome do
   aparelho pareado (parte do nome serve) ou o endereço `AA:BB:CC:DD:EE:FF`.
3. Abra o jogo nos dois. No Android 12+ o app pede a permissão **Dispositivos próximos** (`BLUETOOTH_CONNECT`) na 1ª vez:
   **permita**, senão o enlace não abre. O enlace reconecta sozinho a cada 2 s.
4. Siga o 3.1 a partir do passo 3. Pode usar junto com a LAN e o servidor.

### 3.4 O que olhar nos logs (`adb logcat -s re5`)

`steam_lan` mostra "Identidade LAN lida de ...", o pedido de entrada ("pede para entrar"), "Host aceitou o pedido",
o ping/estatísticas e quedas; `bt_link` mostra o enlace abrindo e reconectando.

## 4. Limitações conhecidas

- **Bluetooth clássico:** 20-60 ms de ida e volta e poucas centenas de KB/s; o co-op é limitado a 60 fps de propósito
  (`RE5_COOP_FPS`, 0 desliga) para não inundar o enlace. Parceiro distante ou Wi-Fi 2,4 GHz saturado piora.
- **O perfil não se edita dentro do jogo no Android** (sem F12/três dedos): só pelo launcher, e vale na próxima abertura.
  Só o painel de aceitar/recusar funciona no jogo.
- **Um pedido de entrada por vez**; um segundo jogador recebe "não permitido" enquanto o primeiro espera.
- O ID é por aparelho (`maq=` no arquivo): **não copie o `re5_lan.ini` de um aparelho para o outro** (o runtime gera ID
  novo se a chave for de outra máquina, mas nome e país ficam).
- Rede com isolamento de clientes bloqueia o P2P: use o servidor (3.2). Firewall do host: UDP 27015-27031.
- O servidor só repassa pacotes; soma uma ida e volta ao PC (o ping mostrado já inclui isso).
- A configuração do launcher só é relida quando o jogo abre; mudar o servidor/Bluetooth com o jogo aberto não vale.

## 5. O que NÃO deu para testar

- **Nenhum teste em aparelho** (sem 2 aparelhos nesta sessão): o fluxo completo (criar sala, entrar, aprovar pelo toque,
  jogar um capítulo) e o desempenho do co-op no A54 estão **por validar**.
- **Bluetooth real (RFCOMM):** só o mesmo código sobre TCP de loopback (`lan_bt`); `BtLink.java` e o `AF_BTH` do
  Windows não foram exercitados com dois aparelhos pareados, nem a permissão de Android 12+.
- **Toque no painel "Aceitar" no Android:** a lógica e a ordem de eventos foram revisadas e compiladas, mas não
  exercitadas com um dedo de verdade. Os eventos do toque nativo (`touch_ui`) e do modo Java (`RE5_TOUCH_JAVA`) chegam
  por caminhos diferentes; no modo Java, a `TouchControlsView` pode cobrir o painel (nesse caso use
  `RE5_LAN_AUTO_ACCEPT=1`).
- **Diálogo do launcher** (campos novos, validação do servidor): compilado só com `javac` sem o Gradle; não visto na tela.
- **Código gerado completo** (APK, `re5.exe` de verdade): não compilado; o `ctest` usou o stub.

## 6. Para quem for juntar as branches (coordenação)

Pontos prováveis de conflito de `merge`, todos pequenos:

- `android/.../LauncherActivity.java`: bloco `LanConfig` / `saveLanConfig` / `showLanDialog` / `refreshLan` e o card do
  multiplayer (linhas ~620-640 e ~830-1000). Se a sessão da barra do launcher mexer ali, manter os campos `server`,
  `bluetooth` e `maq`.
- `runtime/src/win32/user32.c`: uma linha nova antes de `re5_touch_ui_event(e)` em `re5_user32_handle_event`. Se a
  sessão do toque reordenar esse trecho, **`re5_lan_menu_pending_event(e)` tem que ficar antes do toque nativo**.
- `android/app/src/main/assets/i18n/*.json` e `scripts/android_i18n.py`: 12 chaves novas (adicionadas, nenhuma alterada).
  Em conflito, junte as duas listas de chaves. Atenção: **não regere** os JSON pelo script — os JSON do repositório já
  não coincidem com a saída do script (tem chaves que só existem nos JSON).
- `runtime/src/win32/steam_lan.c`: todo `re5_mutex_lock/unlock(&g_mu)` virou `lan_lock()/lan_unlock()`. Código novo
  que travar o `g_mu` deve usar essas duas funções.
