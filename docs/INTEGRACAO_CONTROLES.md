# Integração dos controles na tela (toque)

Branch `claude/toque-integracao-af4639`, a partir de `integracao-android`. Escopo: só os controles de toque
(`runtime/src/win32/touch_ui*.c`, `TouchConfig/TouchControlsView/ControlsOptions/TouchPanel/GameActivity`,
`tests/unit/test_touch_ui.c`). Nada de multiplayer, barra de extração do launcher, `GpuDriverManager` nem FSR.

**Nada aqui foi rodado no aparelho.** O que está verificado: `ctest` do toque (host), compilação Java
(`gradlew assembleDebug`), sintaxe do C para Android (clang do NDK r27, `-fsyntax-only`). O resto está em
"Como testar no aparelho".

## 1. O que mudou (os seis pedidos)

| # | Pedido | Como ficou |
|---|---|---|
| 1 | Sem botão de painel nem ícone de esconder; **voltar** abre um painel lateral | O painel (`TouchPanel.java`) abre e fecha com o botão/gesto de voltar do aparelho. `GameActivity.dispatchKeyEvent` consome `KEYCODE_BACK` (DOWN e UP) e `onBackPressed` não chama `super`: o voltar **não chega ao SDL** (que o entregaria como "voltar"/pausa do jogo) e **não fecha a activity**. Voltar de gamepad físico segue direto para o SDL como antes. O painel não pausa o jogo; enquanto aberto, o jogo não recebe toque (fundo clicável + `panel=1` no runtime solta todos os dedos). Tocar fora do painel, ✕ ou voltar de novo fecha. ⇄ troca o lado (guardado em `touch_panel_side`). As duas "pílulas" do `TouchControlsView` (⚙ PAINEL e 🎮/✋) foram removidas. |
| 2 | Transparência de 1% a 100% | Controle deslizante "Opacidade dos controles" 1–100% (pref `touch_opacity`, em `re5_settings`), aplicado **ao vivo** a todos os botões, ao analógico e aos textos (nenhum vértice passa de `1,18 × opacidade` de alfa; testado). 100% = o desenho de fábrica (os botões têm fundo translúcido de propósito: 28%); 1% = quase invisível, mas os botões continuam funcionando. Antes o piso era 20%. |
| 3 | Controles sempre visíveis | Todos os botões de jogo passaram a `SHOW_ALWAYS` e o analógico é sempre desenhado (menus, vídeos, carregamentos). Só os **menu-only** continuam como eram: VOLTAR (B do menu) e OK (só em "menus por botões"). O esconder-com-controle-físico ficou **desligado por padrão** (pref nova `touch_autohide_pad`; a antiga `touch_hide_with_pad` era `true` e é ignorada). Ver a causa provável do sumiço em "Achados". O usuário esconde tudo no painel ("Mostrar os controles na tela") ou botão a botão ("Botões visíveis"). |
| 4 | Analógico melhor | Flutuante **ou fixo**; zona morta 0–40%; curva de resposta (expoente 0,5–2: menor = mais sensível); tamanho 50–200% (alcance do analógico); posição pelo editor de layout. Multitoque: o dedo do analógico não se perde ao passar por cima de botões, nem quando um 2º dedo toca o lado esquerdo; id repetido sem UP deixa de prender botão; perda de foco/segundo plano solta tudo. |
| 5 | Botões que faltavam | Ver tabela abaixo. Acrescentado: **VIRAR** (virada rápida) e visibilidade por botão. O editor de layout (mover/pinça) continua e agora **abre dentro do jogo** também no toque nativo (antes o botão "Controles" da tela de carregamento não fazia nada sem a View). |
| 6 | Revisão de bugs/custo | Ver "Achados" e "Custo por quadro". |

### Mapa dos botões contra o controle do RE5 (layout "tipo D" usado pelo projeto)

| Função no jogo | Entrada XInput | Controle na tela | Situação |
|---|---|---|---|
| Andar | LS | analógico | ok |
| Câmera/mira livre | RS | arrastar no lado direito (e a partir do botão de tiro) | ok |
| Mirar | LT | MIRA (liga/desliga) | ok |
| Atirar / facada | RT | TIRO (segurar) | ok |
| Faca pronta | LB | FACA (liga/desliga) | ok |
| Correr | A | CORRE (liga/desliga) | ok |
| Recarregar | (mira) + A | RECAR | ok |
| Ação / confirmar | X | AÇÃO | ok |
| Parceiro / cancelar | B | PAR (e VOLTAR no menu) | ok |
| Inventário | Y | INV | ok |
| Mapa | RB | MAPA | ok |
| Troca (Back) | Back | TROCA | ok |
| Pausa / menu | Start | II | ok |
| Atalhos de item/arma | D-pad (8 direções) | setas | ok |
| **Virada rápida** | analógico para trás + A | **VIRAR** (novo) | novo, a calibrar no aparelho |
| L3 / R3 | LTHUMB / RTHUMB | — | **não** adicionados: não encontrei uso no layout do projeto nem nos menus; fáceis de acrescentar (`bits` na tabela `k_def`) se o jogo usar |
| Trocar arma ciclicamente | — | — | o RE5 troca pelo inventário/atalhos do D-pad; sem botão próprio |

O VIRAR é um pulso de 300 ms (`QTURN_MS`) de `A` + analógico esquerdo totalmente para trás (`ly = -1`), por cima do que o
usuário estiver fazendo no analógico. **É a parte menos certa**: a combinação é a da virada rápida dos RE anteriores e
não foi confirmada em partida; se não virar, ajustar `QTURN_MS`/os bits (um lugar só, `flush()` em `touch_ui.c` e `sendPad()` no Java).

## 2. Achados (bugs) corrigidos

1. **Crítico: o toque nativo derrubava o jogo com `RE5_GFX=vk2`.** `touch_ui_draw.c` usa `CreateStateBlock`, `SetFVF`,
   `SetTextureStageState` e `DrawPrimitiveUP`; o device do vk2 deixa esses métodos como `vk2_nyi`, que aborta (D8). O
   `lan_menu.c` já se protegia (`re5_gfx_mode() == RE5_GFX_VK2`), o toque não. Correção em dois níveis: (a) o runtime
   continua processando o toque no vk2 mas **não desenha** (log único); (b) `GameActivity` usa os **controles em View**
   (`TouchControlsView`) sempre que o renderizador é o vk2 (pref `gfx_renderer=vk2` ou `RE5_GFX=vk2` no `re5_env.txt`),
   com o painel/opacidade/analógico/VIRAR também portados para ela. Pendência real: desenhar o toque nativo pelo vk2
   (abaixo).
2. **Vibração dentro do mutex.** `vibrate()` (JNI → `Vibrator`, IPC de binder) rodava com o mutex do toque travado e o
   desenho (`re5_tui_build`/`tick`, thread de render) esperava por ele: um engasgo de quadro a cada botão apertado. Agora
   marca `vib_pending` e vibra **depois de soltar** o mutex.
3. **Botão preso com id de dedo repetido** (DOWN duas vezes sem UP): o slot era liberado sem soltar o controle que ele
   segurava. Novo `finger_cancel()` usado por esse caminho, pelo fim do toque e pela troca de contexto.
4. **Corrida no mutex.** `lock()` criava o `SDL_mutex` sem proteção e agora há uma 3ª thread (UI do Android, pelo JNI):
   criação por `SDL_AtomicCASPtr`. O mesmo para a 1ª leitura de `re5_touch_ui_enabled()` (travada por spinlock; o valor só
   é publicado depois do layout lido).
5. **Segundo plano/foco perdido não soltava os dedos** (`PLANO_TESTE` item 12 estava só como desejo): `SDL_WINDOWEVENT_FOCUS_LOST`
   e `SDL_APP_WILLENTERBACKGROUND` agora fazem `CANCEL`.
6. `re5_tui_set_option` recentrava o analógico (`stick_visual_reset`) mesmo com o dedo nele; agora só sem dedo.
7. Por que "os controles somem no menu principal e voltam ao tocar": havia duas causas no código — o esconder-com-controle
   (`hide_with_pad`, ligado por padrão) dispara por qualquer tecla/movimento "físico" visto pelo runtime e só volta no 1º
   toque, e os botões de jogo eram `SHOW_GAMEPLAY`, então no menu só restavam poucos. Não consegui reproduzir no aparelho
   (qual das duas é a do usuário); as duas foram eliminadas.
8. Java: o editor de layout dentro do jogo e o botão "Controles" da tela de carregamento não funcionavam no toque nativo
   (`touchView == null`); os avisos de controle/teclado conectado também sumiam (viram `Toast` quando não há View).

## 3. Custo por quadro (medido no host, `tests/unit/test_touch_ui.c::test_cost`)

Regra: **nenhuma alocação por quadro**; a geometria só é regerada quando algo visível mudou.

* `re5_tui_build` calcula uma assinatura FNV-1a (~100 palavras) do estado visual; com a mesma assinatura e o mesmo vetor de
  saída ele devolve o resultado do quadro anterior **sem regerar nenhum triângulo**. Quadro parado (nenhum dedo): 0,24 µs;
  100 quadros seguidos → 1 geração (testado com contador `re5_tui_stat_rebuilds`).
* Quando regera (dedo mexendo o analógico, botão aceso, opção mudou): ~49 µs no host em build Debug (`-O0`); o A54 é
  bem mais lento, mas o valor só conta nos quadros com mudança.
* Menos vértices por quadro (era o que o `DrawPrimitiveUP` copiava e a GPU rasterizava): círculo de 28 → 20 lados (flecha do arco de
  0,5 px num botão de 40 px de raio: invisível), seno/cosseno de uma tabela calculada uma vez (antes ~1,5 mil `sinf`/`cosf`
  por quadro) e **texto por retângulos gulosos** (traços verticais da fonte viram um quad só). Layout completo a 1280×720:
  9306 vértices antes (medido no commit anterior) → **6462 depois (já com o botão novo)**, 129 KB por quadro no `DrawPrimitiveUP`
  (limite do vetor: 16384, com teste de folga de 30%).
* Locks por quadro: 5 (`set_source`, `set_gameplay`, `tick`, `set_aspect`, `build`), sem contenção.
* JNI/Java por quadro: **zero**. O painel só existe enquanto aberto (a View é criada na 1ª abertura e removida ao fechar);
  o JNI só roda quando o dedo mexe num controle do painel.
* Não medi no aparelho. O que **ainda** custa por quadro e não é meu escopo medir: `CreateStateBlock`+`Capture`/`Apply` do
  `D3DSBT_ALL` em `touch_ui_draw.c` (uma vez por quadro com controles visíveis, que agora é sempre). Se o profile mostrar
  peso, trocar por salvar/restaurar só os ~25 estados que o desenho mexe.

## 4. Arquivos

* C: `runtime/src/win32/touch_ui.c` (lógica, opções, JNI `nativeTouchOption`/`nativeTouchReload`), `touch_ui_draw.c`
  (guarda do vk2, `MAX_VTX` 16384), `runtime/include/re5/touch_ui.h` (`re5_tui_apply_file`, `re5_tui_set_panel`,
  `RE5_TUI_QTURN`, `re5_tui_stat_rebuilds`).
* Java: `TouchPanel.java` (novo), `ControlsOptions.java` (uma lista de opções para o painel, o diálogo do editor), `TouchConfig.java`
  (opções novas no `touch_layout.cfg`, `exportAndReload`), `GameActivity.java` (voltar, painel, editor, vk2→View),
  `TouchControlsView.java` (paridade no modo clássico), `SettingsActivity.java` (opções no launcher),
  `org/libsdl/app/SDLActivity.java` (2 `native`).
* i18n: `scripts/android_i18n.py` (+45 entradas) → `assets/i18n/{en,es,zh,ru,ja}.json`; só acrescentou, não alterou nem tirou nenhuma chave.
* Arquivo de layout: novas chaves `stick_mode`, `stick_dead`, `stick_curve`, `stick_size`, `hide_<id>`, `qturn=x,y,s`;
  `opacity` aceita 0,01–1; `hide_with_pad` agora vale 0 por padrão.

Prefs novas em `re5_settings`: `touch_stick_fixed`, `touch_stick_dead`, `touch_stick_curve`, `touch_stick_size`,
`touch_hide_<id>`, `touch_autohide_pad`, `touch_panel_side`.

## 5. Como testar no aparelho (Galaxy A54, APK único do coordenador)

Antes: o app grava `touch_layout.cfg` a cada abertura (`TouchConfig.export`); o log deve mostrar `touch_ui: toque nativo
ligado` e `layout de toque lido de ... (N entradas)`. Para forçar o clássico, `touch_mode=java` nas Configurações.

| # | Teste | Esperado |
|---|---|---|
| 1 | Em jogo, botão **voltar** (e depois o gesto) | abre o painel pela direita; o jogo **não pausa nem fecha**; voltar de novo fecha |
| 2 | Painel aberto: tocar na tela do jogo, no tiro, no analógico | nada chega ao jogo; ao fechar, nenhum botão fica preso |
| 3 | Deslizar "Opacidade dos controles" de 100% a 1% | botões, textos e analógico esmaecem ao vivo; a 1% quase somem e continuam funcionando; reabrir o jogo mantém o valor |
| 4 | Menu principal, vídeo de abertura, tela de carregamento | **controles sempre na tela**, sem sumir (nem depois de usar teclado/controle) |
| 5 | "Mostrar os controles na tela" desligado; "Botões visíveis" desmarcando um | tudo some / só aquele botão some; voltar reabre o painel para religar |
| 6 | Analógico flutuante x fixo | flutuante nasce no dedo; fixo só pega na área do desenho e a câmera segue no lado direito |
| 7 | Zona morta, curva, tamanho | o personagem não "anda sozinho" com zona morta maior; curva menor = reação mais rápida |
| 8 | Andar + câmera + atirar + mirar juntos; deslizar o analógico por cima de CORRE | nada perde o dedo; o botão debaixo não dispara |
| 9 | **VIRAR** correndo | vira 180°; se não, calibrar `QTURN_MS`/combinação |
| 10 | "Editar posição e tamanho" no painel; salvar; "Restaurar posições padrão" | edita por cima do jogo (arrastar move, pinça muda tamanho), o runtime relê o layout ao salvar; restaurar volta ao padrão |
| 11 | Segundo plano e voltar com dedo no tiro | sem botão preso, câmera não gira sozinha |
| 12 | fps com os controles (nativo, DXVK): comparar com o commit anterior | sem queda; ver `custo por quadro` acima |
| 13 | **vk2** (Configurações > Gráficos > vk2) | sobem os controles em View (clássicos); painel e voltar iguais; sem aborto `vk2_nyi` |

## 6. Pendências e riscos

* **Desenhar o toque nativo no vk2.** Hoje vk2 usa a View (mais custo de CPU/GPU que o nativo). O caminho certo é o vk2
  expor um desenho próprio de triângulos coloridos pré-transformados no `Present` (pipeline mínimo), porque o device do
  vk2 não tem `SetFVF`/`DrawPrimitiveUP`/`StateBlock` e emular isso com shaders DXSO escritos à mão no `touch_ui_draw.c`
  não é verificável sem o aparelho. É trabalho no vk2, fora do meu tema.
* VIRAR (combinação e tempo) e **L3/R3** dependem de conferir no jogo.
* O painel pode, num aparelho com `Predictive Back` forçado, receber o voltar como `onBackPressed` em vez de tecla: os dois
  caminhos estão cobertos, mas só o aparelho confirma.
* Nitidez: o desenho nativo continua no back buffer do jogo (360p no A54); limite já documentado no plano de teste do toque nativo.
* O `ctest` completo no host tem 5 falhas **que já existiam** antes desta branch (ver "Estado dos testes").

## 7. Estado dos testes

Host (Windows, gcc/ninja do WinLibs, `RE5_GENERATED_DIR=generated/stub`, build Debug):

* `ctest -R touch_ui`: passa (testes novos: opacidade 1–100%, painel, analógico fixo/flutuante, zona morta/curva/tamanho, VIRAR,
  botão escondido, robustez de dedos, `apply_file`, custo/cache).
* `ctest` completo: 38 de 46 passam, 3 pulados (`wmvcore`, `difftest_cpu`, `difftest_override`, sem dados do jogo). Falham 5, **todos
  também no commit anterior** (`37337f06`, build limpo numa árvore separada): `user32`, `d3d9`, `d3d9_query_lag`, `d3d9_host`,
  `dinput8` (SEGFAULT do host; `user32`, `d3d9` e `dinput8` conferidos no baseline, os outros dois não foram reexecutados lá).
  Não têm relação com o toque; não investiguei a causa.
* Android: `gradlew assembleDebug` (JBR do Android Studio) ok; `touch_ui.c` e `touch_ui_draw.c` passam em `clang -fsyntax-only`
  com o NDK r27 (alvo `aarch64-android29`). O código gerado inteiro não foi compilado, nem o APK completo.
