# Pico de fps depois de girar o celular (2026-12-07)

**Estado (2026-12-07, A54): causa provável identificada, fora do jogo: impulso de clock que o
sistema dá ao girar a tela.** Evidência:
- usuário: ao girar, CPU e GPU sobem junto com o fps (+10 ou mais); o fps cai ~2 s depois; em
  áreas pesadas o ganho é menor; no fim do teste girar não fazia mais nada;
- `work/android/rotacao_rot2` (14 rotações em 90 s): a tela ficou em 60 Hz o tempo todo (sem troca
  para 120 Hz); quadros na tela a 2 ou 3 vsyncs;
- logo depois: estado térmico 2 (moderado, pele 44,4 °C) e `gpu_max_clock` = 221 MHz = o mínimo da
  tabela (até 949 MHz). Com o teto térmico no mínimo, o impulso não tem para onde subir: por isso
  girar não fazia mais nada no fim;
- o código não muda nada na rotação (abaixo), e o efeito é igual na DXVK e no vk2.

Leitura: o jogo roda abaixo do que a GPU dá porque o governador (Interactive) a deixa em 221–455 MHz
com 70–85% de uso; o impulso mostra o fps com clock alto, não um defeito do renderizador. Repetir o
impulso de forma contínua esquenta e cai no mesmo teto térmico. Falta medir, com o celular frio e
uma rotação a cada ~40 s, o `gpu_teto_mhz`/`gpu_mhz` no pico (script já grava).

## Sintoma (relato do usuário, contador do próprio jogo)

| Renderizador | Antes | Logo depois de girar | Depois | Volta a |
|---|---:|---:|---:|---:|
| vk2 | ~30 | ~40+ | cai aos poucos | ~30 |
| DXVK 1.9.2b | 12 | 24 | 18 | 12 |

Uso de GPU ~80% e de CPU ~60% quase iguais nas duas fases; clock da GPU sobe pouco. Repetir a
rotação repete o pico. (À parte: a DXVK passa de 60 fps no menu e o vk2 não. Esperado: o vk2 no
Android usa FIFO, `swap_req` em `vk2_dev.c`, e pede 60 Hz com `ANativeWindow_setFrameRate`; a DXVK
pega MAILBOX.)

## O que o código mostra

- `GameActivity`: `sensorLandscape` com `configChanges` de orientação. Girar = paisagem ↔ paisagem
  invertida; a Activity não é recriada, a superfície não é destruída (o portão de
  `d3d9_host.c` não fecha) e o tamanho da janela não muda. O app não recebe nada além de
  `SDL_DISPLAYEVENT_ORIENTATION` (sensor em `SDLSurface.onSensorChanged`).
- As duas swapchains são criadas com `preTransform = IDENTITY` (`vk2_ctx.c swapchain_build`,
  `vulkan_presenter.cpp` da DXVK): o compositor gira a imagem. Por isso o Android devolve
  `VK_SUBOPTIMAL_KHR` em todo present em paisagem (comentário da receita do NFSU2 em
  `tools/nfsu2-reference/ports/dxvk_android/prepare.py`). As duas ignoram o SUBOPTIMAL (a DXVK pelo
  patch dessa receita, o vk2 por não tratar o código), então **a rotação não recria a swapchain
  nem muda modo de apresentação, resolução, render targets ou quadros em voo** em nenhuma das duas.
- Como o efeito aparece igual na DXVK e no vk2 (sincronização, present e fila diferentes), e o
  único evento do lado do app é o de orientação, a explicação mais provável está **fora do
  renderizador**: composição do SurfaceFlinger (tipo de composição da camada, transformação) ou
  gerência de energia do SoC disparada pela rotação (impulso de frequência que decai).
- 12 → 24 fps é o tempo de quadro caindo à metade com clock e uso da GPU quase iguais. Um aumento
  temporário da frequência do barramento de memória (MIF/DDR), que o overlay não mostra, explicaria
  isso; é **hipótese**, a medir (coluna `df_mif`).

## Instrumentação (só com `RE5_FPS_LOG=1`; sem ela nada muda)

- vk2: linha `apresentação por s:` — com `VK_GOOGLE_display_timing` (ligada só com a medida):
  período da tela, quadros na tela, intervalo em vsyncs (1/2/3/4+), margem e espera no
  compositor; SUBOPTIMAL no acquire e no present; tempo da thread do jogo fora e dentro do Present.
- user32: `orientação da tela: N` no instante da rotação (qualquer renderizador).
- `scripts/android_rotation_probe.py`: logcat + amostrador no celular (período da tela, GPU, núcleos
  0/4/7, temperatura, **todas as devfreq**), quadros da camada do jogo no SurfaceFlinger
  (`--latency`: fps real na tela, qualquer renderizador) e fotos do `dumpsys SurfaceFlinger`
  (DEVICE/CLIENT, transformação) antes e 1 s/10 s depois de cada rotação. Sai `report.txt` com as
  médias antes / pico (0–5 s) / queda (5–30 s) / depois (30–45 s).

## Como medir

1. Launcher → Avançado: `RE5_FPS_LOG=1`. Mesma cena parada, celular frio.
2. `python scripts/android_rotation_probe.py --secs 150 --label dxvk` ; espere 20 s, gire, espere
   ~45 s, gire de novo (3 vezes). Repita com `--label vk2` no vk2.
3. Ler o `report.txt`:
   - `fps_tela` sobe junto com `df_mif` (ou outra `df_*`/`cpu*_mhz`) e cai no mesmo ritmo →
     energia/DVFS. Próximo passo: ver se dá para pedir o mesmo de forma sustentada (ADPF/
     PerformanceHint já existe; `GameManager`/modo de jogo; não forçar clock).
   - Foto do SurfaceFlinger muda (CLIENT → DEVICE, ou transformação) e `vk2p.espera_compositor_ms`
     /`intervalo_ms` mudam sem mudança de clock → composição. Próximo passo: pré-rotação
     (`preTransform = currentTransform` e projeção girada no blit final), uma correção por vez.
   - Nada disso muda e só `vk2.gpu_ms` cai → a GPU de fato fica mais rápida por outro motivo:
     repetir com Perfetto (`scripts/android_trace.py`) nas três fases.

## Não feito

- Nenhuma correção: sem medida não há causa (regra do pedido e do D8).
- A DXVK não recebeu a linha de display timing (o `--latency` do SurfaceFlinger cobre o fps real).
