# Integração do FSR 1.0 (vk2 + launcher)

Estado: **implementado e ligável; só a parte pura foi testada sem GPU**. O desenho em si (EASU/RCAS na tela)
nunca rodou numa GPU nesta sessão: ver "Como testar" no fim. Branch `claude/fsr-integracao-8b8039`.

## Por que "não consigo colocar o FSR"

`grep -ri fsr` no começo da sessão achava só texto: a linha `"FSR 1.0 (AMD FidelityFX)"` nas traduções
(`scripts/android_i18n.py`, `i18n/ja.json`, `i18n/zh.json`) e a frase em `docs/PLANO_APP_ANDROID.md` dizendo que o
FSR aparecia "desativado, próxima versão". A `SettingsActivity` atual nem tem mais a linha desativada, e no runtime
não havia FSR nenhum: o Present do vk2 só fazia `vkCmdBlitImage`. Ou seja, não existia o que ligar.

Mais um motivo estrutural: no Android o vk2 pede ao compositor um buffer do tamanho do back buffer
(`window_geometry`, `ANativeWindow_setBuffersGeometry`) e o compositor estica para a tela. Com isso a swapchain
nunca é maior que a imagem do jogo, e não há onde um FSR escrever. Ligado o FSR, esse pedido não é feito: a
swapchain fica do tamanho da tela e o vk2 faz o upscale.

## O que foi feito

### Runtime (`runtime/src/gfx/vk2/`)

| Arquivo | O quê |
| --- | --- |
| `vk2_fsr_math.c/.h` | Parte pura (sem Vulkan): opções `RE5VK2_FSR*`, retângulo de destino (letterbox), constantes do EASU, atenuação do RCAS e escala → resolução. |
| `vk2_fsr.c/.h` | Pipelines, descritores, imagem intermediária e gravação dos passes no Present. |
| `shaders/fsr_easu.frag`, `shaders/fsr_rcas.frag` | GLSL 450, adaptados do `ffx_fsr1.h` da AMD (MIT). |
| `vk2_fsr_spv.h` | O SPIR-V embutido (Vulkan 1.0, só capacidades Shader e ImageQuery). Gerado por `scripts/gen_vk2_fsr_spv.py`. |
| `vk2_dev.c` (+35 linhas), `vk2_core.h` (+2) | Ganchos: `swapchain_adopt` cria as pipelines; `window_geometry` não pede buffer pequeno; `v_Present` chama o FSR antes do caminho de sempre. |

O vertex shader é o `k_blit_vs_spv` que já existia (triângulo de tela cheia por `gl_VertexIndex`).

### Como o Present funciona com o FSR ligado

A swapchain não tem `STORAGE`, então os passes são de **fragmento** (como o caminho "render" do Adreno), não compute:

1. `RE5VK2_FSR_SHARP=0`: um passe, **EASU**: back buffer → imagem da swapchain.
2. nitidez > 0 (padrão 0,6): **EASU** → imagem intermediária (formato da swapchain, tamanho do retângulo de
   destino, criada na primeira vez e refeita se o tamanho mudar) → **RCAS** → swapchain.
3. O jogo continua desenhando no tamanho que pediu (CreateDevice/Reset); o back buffer não muda.
4. Fora do retângulo (letterbox) o passe final limpa para preto (`loadOp = CLEAR`); tela cheia usa `DONT_CARE`.
5. **HUD de co-op**: se há retângulos (`re5_lan_hud_rects`), a imagem vai de `COLOR_ATTACHMENT` para
   `TRANSFER_DST`, o `vk2_hud_record` copia por cima (como depois do blit) e ela vai a `PRESENT_SRC`. Sem HUD
   não há essa transição. Sem `TRANSFER_DST` na swapchain (Adreno), o HUD não aparece, como já era no caminho "render".
6. Custo de CPU por quadro: ~15 chamadas Vulkan; descritores por envio (`VK_SLOTS`), só atualizados quando a view
   do back buffer muda. Sem alocação por quadro.
7. Quando a origem já tem exatamente o tamanho da saída inteira (1:1, tela toda), o FSR não roda e vale o
   blit de sempre. 1:1 com barras (origem menor que a tela, sem esticar) ainda roda o EASU no retângulo.

**Desligado (padrão)**: `vk2_fsr_requested()` é falso, nenhum recurso é criado e o `v_Present` cai no `if/else`
anterior sem mudança. A única diferença no caminho antigo é uma chamada a `vk2_fsr_requested()` (lê uma variável
estática) por Present.

### Opções (variáveis de ambiente)

| Variável | Valores | Padrão |
| --- | --- | --- |
| `RE5VK2_FSR` | `1` liga | desligado |
| `RE5VK2_FSR_SHARP` | 0..1. 0 = sem RCAS (um passe a menos). 1 = RCAS no máximo (0 paradas); 0,6 = 0,8 parada | 0,6 |
| `RE5VK2_FSR_SCALE` | 0,25..1 (ou 25..100 em %). Fração da **altura da saída** em que o jogo deveria desenhar. **Só informativa no vk2**: o vk2 não muda a resolução do jogo (ver abaixo); ele avisa no log se a resolução real não bate | sem valor |
| `RE5VK2_FSR_FILL` | `1` estica até preencher a tela; senão mantém a proporção, com barras pretas | 0 no vk2; **1 no launcher Android** |

Por que o vk2 não aplica a escala sozinho: o jogo calcula viewport, render targets de pós-processamento e HUD a
partir da resolução que ele mesmo leu do `config.ini` e passou ao `CreateDevice`. Trocar o tamanho do back buffer
por baixo dele deixaria viewport maior que a imagem. A resolução interna é então a do próprio jogo (`config.ini`
→ `[DISPLAY] Resolution`), e o FSR reescala dela para a tela. No PC, ponha a resolução desejada no `config.ini` e
use tela cheia (a swapchain acompanha a janela) ou aumente a janela.

### Launcher Android (aba Gráficos → seção "FSR 1.0 (AMD FidelityFX)")

- **Usar FSR 1.0** (`fsr_enabled`): liga; se o renderizador não for o vk2, troca para ele (aviso na tela), pois o FSR só existe lá.
- **Escala do FSR** (`fsr_scale`): Resolução interna acima / 50% Desempenho / 59% Equilibrado / 67% Qualidade /
  77% Qualidade máxima / 100%. Escolher uma escala grava `[DISPLAY] Resolution` no `config.ini`
  (altura = escala × lado menor da tela, 16:9, pares; mesma conta de `vk2_fsr_internal_res`). No A54 (2340x1080):
  50% = 960x540, 59% = 1134x638, 67% = 1288x724, 77% = 1480x832, 100% = 1920x1080. A linha "Resolução interna" passa
  a mostrar o valor gravado.
- **Nitidez (RCAS)** (`fsr_sharp`): Média (padrão, 0,6) / Desligada / Suave (0,3) / Forte (0,85).
- **Esticar para preencher a tela** (`fsr_fill`, padrão **ligado**).
- `GameActivity` exporta `RE5VK2_FSR=1`, `RE5VK2_FSR_SHARP`, `RE5VK2_FSR_SCALE` e `RE5VK2_FSR_FILL=1` antes de o jogo abrir. Também dá para pôr as variáveis no `re5_env.txt` (aba Avançado).
- Textos em português e em `assets/i18n/{en,es,ja,ru,zh}.json` (gerados por `scripts/android_i18n.py`).

**Por que "esticar" é o padrão no Android**: hoje o compositor já estica a imagem do jogo para a tela inteira, e os
botões do toque nativo e o toque direto nos menus assumem esse mapeamento (coordenada normalizada da tela =
coordenada normalizada do back buffer). Com barras (letterbox), os dois ficam deslocados. O letterbox continua
disponível (desligar o interruptor), mas o mapeamento do toque precisa ser corrigido pela sessão do toque
(a conta do retângulo é `vk2_fsr_fit`). No PC (mouse em tela cheia, `user32.c`) vale o mesmo aviso: o mapeamento
atual é por esticamento, então use `RE5VK2_FSR_FILL=1` se a proporção da tela diferir da do jogo.

## Licença

Os shaders são adaptados do algoritmo EASU/RCAS do `ffx_fsr1.h` (AMD FidelityFX-FSR, MIT). O aviso está em
`third_party/FidelityFX-FSR/LICENSE.txt` e entra em `THIRD_PARTY_NOTICES.txt` (e na cópia dos assets do Android)
por `scripts/gen_notices.py` (componente "AMD FidelityFX FSR 1.0"). O código da AMD não foi copiado: o GLSL foi
reescrito a partir do algoritmo, com as mesmas constantes. Diferenças deliberadas em relação ao original:

- Só a versão de 32 bits (sem `half`/packed), com `textureGather`.
- RCAS sem a remoção de ruído (`FSR_RCAS_DENOISE`, que a AMD também deixa desligada) e com os divisores protegidos
  do zero (`max(4*mx4, 1e-5)`), porque o rcp do hardware da AMD não é garantido no Mali/Adreno.
- As constantes do EASU levam a origem do retângulo de saída em `con3.zw` (letterbox), que o shader subtrai de `gl_FragCoord`.

## Testes

- `tests/unit/test_vk2_fsr.c` (ctest `vk2_fsr`, sem GPU nem código gerado): opções (padrão, limites, lixo, `67` = 67%),
  letterbox (16:9 e 4:3 na tela 19,5:9, mais larga que a tela, esticar, degenerados), constantes do EASU,
  atenuação do RCAS, escala → resolução (os valores do A54 acima) e sanidade do SPIR-V embutido (cabeçalho,
  versão 1.0, só `Shader`/`ImageQuery`, fluxo de instruções fecha no último byte).
- ctest `vk2_fsr_spv`: `scripts/gen_vk2_fsr_spv.py --check` recompila os `.frag` com o `glslc` e compara com
  `vk2_fsr_spv.h` (pula, código 77, sem `glslc`). O glslc vem de `GLSLC=`, do PATH ou do `shader-tools` do NDK
  (achado aqui no NDK do Unity). Ao gerar, o `spirv-val` valida se estiver ao lado.
- Conferido nesta sessão (máquina Windows, sem FFmpeg para o cmake completo): `test_vk2_fsr` compilado direto com
  gcc passa; `vk2_fsr.c`, `vk2_dev.c` e `vk2_draw.c` passam em `gcc -fsyntax-only -Wall -Wextra` (com o `cpu.h`
  gerado); `SettingsActivity` e `GameActivity` compilam com `javac` contra o `android.jar` (única falha: `R`, que é
  gerada pelo Gradle). **Não rodei o `ctest` completo nem o build do runtime/APK.**

## Como testar no aparelho (o que não deu para testar)

Não vi nenhuma imagem: nem a nitidez, nem se a ordem dos canais/gather está certa, nem o desempenho. Ordem sugerida:

1. Build do APK; Configurações → Gráficos → FSR: ligar (vira vk2), escala 67%, nitidez média, esticar ligado.
2. `adb logcat | grep vk2` deve mostrar: `FSR 1.0 ligado (RE5VK2_FSR=1): EASU + RCAS ... swapchain 2340x1080` (a swapchain
   tem que ser do tamanho da tela, não 1288x724) e `FSR 1.0: 1288x724 -> 2340x1080 em (0,0) ...`.
3. Visual: a imagem deve estar nítida, sem cores trocadas (R/B), sem faixas pretas com "esticar" ligado, sem tremor.
   Se aparecer lixo/preto: tente `RE5VK2_FSR_SHARP=0` (isola o RCAS/intermediária) e depois desligar o FSR (volta ao blit).
4. Desempenho: `RE5_FPS_LOG=1` com FSR 67% contra 100% sem FSR (a ~23 fps em HD, a GPU limita). O custo do EASU
   a 2340x1080 no Mali-G68 é a incógnita; o RCAS é um passe extra de leitura+escrita da tela inteira.
5. Desligar "Esticar": 16:9 vira 1920 de 2340 com barras; confirmar que a imagem não distorce (e que o toque direto
   fica deslocado, o que é esperado até a sessão do toque usar `vk2_fsr_fit`).
6. Co-op LAN (HUD de ping): confirmar que o painel aparece por cima da imagem do FSR.
7. PC: `RE5VK2_FSR=1 RE5_GFX=vk2 re5 ...` com `config.ini` em 1280x720 e janela em tela cheia 1920x1080.
8. Se o `textureGather` ou o descritor falhar no Mali, o `vkCreateGraphicsPipelines` aborta com `vk2: ... ->` no log
   (falha alta, D8): não há retorno silencioso ao blit.

## Pendências e riscos

- Mapeamento do toque/mouse com barras (acima).
- O `RE5VK2_FSR_SCALE` não muda a resolução do jogo no vk2 (decisão acima); no Android quem grava a resolução é o launcher.
- No PC o vk2 não redimensiona a janela: o ganho do FSR só existe se a janela/tela cheia for maior que a resolução do jogo.
- FSR 1.0 espera entrada em espaço gama (perceptual): é o caso do back buffer UNORM do RE5. Se a swapchain cair num
  formato `_SRGB` (o `vk2_ctx.c` só o escolhe se não houver UNORM), a saída seria codificada duas vezes; é o mesmo
  limite do caminho "render" que já existia.
- Sem HDR, sem `RE5VK2_FSR` dinâmico em jogo (vale a partir do arranque).
