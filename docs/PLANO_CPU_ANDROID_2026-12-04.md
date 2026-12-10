# Plano: mais fps no Android pela CPU, usando os 4 A78 (04/12/2026)

Base: vk2 no A54 (pico 45,5 / média 36, `STATUS.md` 24/11). Daqui para frente a GPU deixou de ser o
limite óbvio, e a CPU no Android quase não andou: as rodadas de 23–24/11 (`STATUS.md:1055`) mediram
tudo com a DXVK, onde a espera no `Present` escondia qualquer ganho de CPU. Este plano junta o que já
foi medido, o que o código mostra hoje e o que falta medir, em frentes com chave de liga/desliga e
critério de saída.

## 1. O que sabemos (com fonte)

| Fato | Fonte |
|---|---|
| O quadro da MT Framework é em série: principal → render. Na DXVK a render passava ~78% parada esperando a principal. | `STATUS.md:1057` |
| A principal espera **29% do tempo em `0x0042755B`** (327 sonos/s de ~0,9 ms). É o `WaitForMultipleObjects` do despachante de jobs `0x00427450`: `ResetEvent`/`SetEvent` acorda os 7 workers, a principal faz a parte dela (`0x004275C0`) e espera os outros. São ~10 "dividir e juntar" por quadro. | `STATUS.md:1059`, IAT `0xF4A204/0C/14`, `config/tracepoints.txt` |
| No A54, 8 workers + principal + render + `dxvk-cs` + driver Mali disputam os 4 A78, que rodam a **~1,7 GHz de 2,4**. Workers ficam 6–11% prontos sem núcleo. No 7030 a principal e a render têm os 2 A78 só para elas. | `STATUS.md:1060`, dossiê §4.6 |
| O giro antes de dormir (`RE5_WAIT_SPIN`, 4000 `yield`) dura ~10–20 µs, contra esperas de ~900 µs: ele quase nunca pega a entrega, e o A/B com 0 deu empate. | `kernel32_sync.c:896`, `STATUS.md:1067` |
| Todos os eventos, mutexes e semáforos do guest passam por **um mutex global** (`g_mu`) + condvar por waiter. Na `re5-main`: 18% `syscall` (futex) + 7% `wait_objects`. | `kernel32_sync.c:948`, `prompts/00_BASE_LEAN` |
| **Toda chamada D3D9 pega o lock global do HLE** (os thunks COM do `d3d9.c:1852` não têm `RE5_THUNK_NOLOCK`). Na render, `re5_guest_unlock_as` = 14,9% da thread. Quem disputa: workers, carregadores e som chamando kernel32. | `thunks.c:204`, `STATUS.md:1063` |
| **`-O2` no código gerado perde no A54** (29 contra 35,6 fps) e ganha 6,5% no PC. O `.text` tem 75 MB. Indício forte de gargalo no cache de instruções e no iTLB do A78, não de instruções a mais. O código gerado não é compilado com `-ffunction-sections`, então hoje não dá para reordenar funções. | `generated/CMakeLists.txt:6`, `STATUS.md` 26/11 |
| No PC, das amostras no código gerado, **53% caem em linhas sem instrução x86 (prólogo e "cola")** e 29% em acessos à memória do guest. A cola é visível no gerado: a cada `call` o chamador grava os registradores alterados em `c->` e relê os 8 GPRs, os 8 XMM e as flags, porque não sabe o que o chamado preserva. | `STATUS.md:1225`, `generated/src/re5_0002.c` (`L_00427450_body`) |
| `tlsdesc_resolver_dynamic` aparece com 1,4–4,5% por thread no A54 (TLS do `libre5.so` carregado por `dlopen`). | `STATUS.md:1063` |
| O `SetThreadPriority` do jogo é ignorado no Android (`re5_thread_apply_priority` só age no Windows). | `thread.c:507` |
| O vk2 grava os comandos Vulkan **na própria thread de render do jogo**; só o present tem thread própria. | `vk2_dev.c:1255` |

**Por que "usar os 4 núcleos" não é uma chave:** o jogo só tem duas cadeias longas (principal e
render). Os workers só ajudam dentro de cada "dividir e juntar". Para os 4 A78 renderem fps é preciso:
(a) que os workers acordem e terminem rápido (para a principal não esperar 29%); (b) tirar trabalho do
host de cima da principal e da render e pô-lo em outro núcleo (vk2 numa thread própria); (c) parar de
afogar os 4 A78 com threads de fundo que derrubam o relógio do cluster; (d) fazer cada thread executar
menos instruções e com menos falta de cache (lifter e layout do binário).

## 2. Fase 0 — medida de entrada no vk2 (obrigatória, ~1 dia, sem código novo)

Tudo no A54, vk2, 360p, `RE5_LEAN=1`, mesmo trecho do benchmark (`scripts/android_bench/`), sem `RE5_FPS_LOG`.

1. **Perfetto** (`scripts/android_trace.py`): por thread, tempo rodando / pronta / dormindo, e quem
   acorda quem. Pergunta: no vk2, quem é o caminho crítico, a principal ou a render? Quanto a principal
   ainda espera em `0x0042755B`?
2. **Relógio do cluster:** `scaling_cur_freq` de `cpu4..7` amostrado junto (o `android_perf.py` já lê
   sysfs). Confirma ou derruba a hipótese "4 A78 ocupados = relógio menor".
3. **`simpleperf stat --app com.re5.recompiled`** com `cpu-cycles,instructions,L1-icache-load-misses,
   iTLB-load-misses,branch-misses` na principal e na render. IPC baixo + muita falta de L1i/iTLB
   confirma a frente F5. Se o aparelho recusar os contadores de hardware, anotar e seguir sem eles.
4. **`simpleperf record`** (`prof_run.py`) com `--call-graph fp` num trecho pesado: ranking por
   símbolo de `re5-main` e `g00457C60`. Sai daqui a lista de funções quentes da F5.

Saída: uma entrada no `STATUS.md` com os números e qual thread limita o quadro no vk2.

## 3. Frentes, em ordem (ganho esperado × risco)

Cada frente: uma chave `RE5_*`, teste em `tests/`, `ctest` verde, APK NDK r27, A/B com
`scripts/android_bench/ab_matrix.py` (2+ rodadas intercaladas, pico e média). Os ganhos abaixo são
estimativas a confirmar, não medidas.

### F1 — Experimentos só de chave (horas, risco zero)
Refazer no **vk2** (na DXVK a espera no `Present` escondia tudo):
- `JobThread=3` e `=4` no `config.ini` (3 workers + principal = 4 A78) contra 8.
- `RE5_WAIT_SPIN=50000` e `=200000` (giro de ~0,1–0,5 ms, na ordem da espera real).
- `RE5_PIN_RENDER=0/1`, `RE5_WORKER_BIG=1`, `RE5_HLE_SPIN=0`.

Se `JobThread=3/4` ganhar, já é o padrão novo para aparelhos com 4 núcleos grandes.

### F2 — Layout e prioridade de threads (1–2 dias, risco baixo)
- Prioridade no Android: principal e render com `setpriority(-8)` (nível de display); som com a dela;
  carregadores e `vk2_warm` abaixo do normal. Ligar o `SetThreadPriority` do guest a `setpriority` no
  Android. **A verificar:** se o Android aceita nice negativo vindo do app. Se recusar, registrar e
  ficar só com a afinidade.
- Layout "2 exclusivos" para 4 A78: principal sozinha num A78 e render sozinha em outro; workers nos
  outros 2 A78 + A55; carregadores, som, `vk2_warm` e pool ETC2 só nos A55. Chave `RE5_CORE_LAYOUT=
  auto|excl|livre`. Diferença para o `RE5_WORKER_LITTLE` que perdeu: os workers ficam com 2 A78, e os
  vídeos (FFmpeg) não vão para os A55.

### F3 — Esperas sem o mutex global (3–5 dias, risco médio)
- Eventos com futex direto na palavra do objeto (`signaled`), sem `g_mu` + condvar no caminho comum.
  `SetEvent` sem ninguém dormindo = um store atômico, sem syscall. `WaitForMultipleObjects(all)` do
  despachante: um contador de pendentes no lugar de varrer os 7 objetos sob o mutex.
- Giro adaptativo por ponto de espera (`site` já existe no `wait_objects`): aprende a duração típica
  de cada site e gira até ~2× isso (teto de ~300 µs) só nos sites curtos (o despachante e o laço dos
  workers, `0x00427870`). Esperas `INFINITE` longas (render esperando a principal) dormem direto.
- Teste: `tests/unit/test_kernel32.c` com espera e sinal entre threads, `all`/`any`, timeout,
  manual/auto reset; `ctest` em laço 50× (o `kernel32` já tem intermitência de tempo).

### F4 — D3D9 fora do lock global do HLE (2–3 dias, risco médio)
Thunks D3D9 com `RE5_THUNK_NOLOCK` e um mutex próprio do device na ponte (`d3d9.c`). Quem usa o
device são duas threads (render desenha, principal chama `Present`), e o vk2 já tem `vk2_lock`. O que
precisa de revisão: o que a ponte toca do estado global do HLE (handles, heap do guest no `Lock`).
Chave `RE5_D3D9_NOLOCK`. Corta a disputa da render com os 8 workers e as threads de fundo a cada draw.

### F5 — Ordem das funções no binário (2–3 dias, risco baixo; nada muda na semântica)
- `-ffunction-sections` no código gerado e no runtime;
  `-Wl,--symbol-ordering-file=config/android_hot_order.txt` gerado do perfil da Fase 0 (funções
  quentes contíguas no início do `.text`). Script `scripts/hot_order.py` (simpleperf → lista).
- Depois, se o contador de iTLB/L1i confirmar: `-O2` **só** nas funções quentes ordenadas (o `-O2`
  global perdeu por tamanho, não por qualidade); `-Os` nas unidades frias.
- Chave de build `RE5_ANDROID_ORDER=ON/OFF`. Teste: o build liga, `nm` confere a ordem.

### F6 — Lifter: registradores preservados entre chamadas (1–2 semanas, maior ganho estrutural, risco alto)
Resumo por função no lifter: quais GPR/XMM/flags ela **lê** antes de escrever e quais **escreve**
(fechamento por ponto fixo no grafo de chamadas diretas; chamada indireta = conservador, como hoje).
No ponto de `RE5_CALL` para alvo conhecido: gravar em `c->` só o que o chamado lê e reler só o que ele
escreve. `ebx/esi/edi/ebp` ficam em registrador do ARM através da chamada quando o chamado os
preserva (push/pop balanceado provado), e os XMM não são relidos em código inteiro. Ataca os 53% de
cola e vale também no PC.
- Chave `lift.call_summaries` em `re5_config.toml`; relift completo; `difftest_cpu`/`difftest_func`
  verdes no PC com `bin_input/`; `test_lifter_gaps` estendido com casos de preservação e de função
  que modifica `ebx`. Nota no `STATUS.md` (o lifter é vendorizado).

### F7 — vk2 com thread de comandos (1–2 semanas, risco médio; só se a Fase 0 mostrar a render no caminho crítico)
A ponte grava os comandos D3D9 num anel; uma thread `vk2-cs` num A78 traduz para Vulkan (como a
`dxvk-cs`). A render do jogo volta mais cedo para a lógica dela. É isto que põe um 3º núcleo grande
para trabalhar de verdade. Pré-requisito: F4 (sem o lock do HLE no meio). Leituras síncronas
(`GetRenderTargetData`, `Lock` com leitura, `GetData`) esvaziam o anel antes.

### F8 — Pequenos (meio dia cada)
- TLS: cache do ponteiro da thread no `CPU` (já existe `fast_tls.h`) nos caminhos quentes que ainda
  leem `__thread`; medir o `tlsdesc_resolver_dynamic` antes e depois.
- Log leve: contadores por quadro sem `clock_gettime` por chamada (a medição custava 24–32% da render).

## 4. O que não repetir (já medido sem ganho)
`-mtune`/`-march`; `-Bsymbolic-functions` sozinho; PGO por instrumentação no PC; workers só nos A55
(`RE5_WORKER_LITTLE`); ADPF, Game Mode e clock da GPU; `RE5_SLEEP_TICK_US`, `RE5_WAIT_SPIN=0` e
`RE5_CPUS=4/6` **na DXVK** (refazer só no vk2, como na F1); `-O2` global no Android.

## 5. Ordem de execução e entregas

| Ordem | Frente | Entrega | Saída |
|---|---|---|---|
| 1 | Fase 0 | números no `STATUS.md` | qual thread limita no vk2; IPC e falta de L1i/iTLB; relógio do cluster |
| 2 | F1 | linhas de `re5_env.txt`/`config.ini` para o usuário | padrão novo se ganhar ≥ 1 fps de média em 2 rodadas |
| 3 | F2 + F4 | APK `app-cpu-thr-1.apk` | A/B por chave |
| 4 | F5 | APK `app-cpu-order-1.apk` | A/B; contadores de iTLB/L1i antes e depois |
| 5 | F3 | APK `app-cpu-wait-1.apk` | espera em `0x0042755B` e futex por segundo antes e depois |
| 6 | F6 | relift + APK | difftest verde + A/B no PC e no A54 |
| 7 | F7 | condicionada à Fase 0 | — |

## 6. Variáveis que contaminam a medida (relato do usuário, 04/12)

- **Aberturas desde a instalação ou desde limpar o cache:** o A54 precisa de ~3 aberturas para chegar ao
  fps normal. Suspeita: cache de texturas ETC2 (~24 mil arquivos, transcodificados de forma síncrona na
  primeira vez, `vk2_res.c:616`) e manifesto de pipelines.
- **Rodada do benchmark no mesmo processo + modo do painel de jogos:** no 7030, o Turbo só vale a partir
  da 2ª rodada (área 1: 55 → 73 de média; área 2: 42 → 46). No modo equilibrado as duas rodadas empatam:
  é política de clock do sistema, não cache nosso.
- **Bluetooth ligado** derruba o fps no A54 (o app não usa Bluetooth: sem permissão no manifesto).
- A área 1 (pouca CPU) mede sobretudo clock e GPU; a área 2 (mais CPU) é a que mede este plano.

- **Modo de jogo do A54 (métricas do próprio sistema, 04/12):** resolução baixa → GPU 75% a ~200 MHz
  (clock mínimo), CPU 50–70%; Full HD alto → GPU 90–99% a 855 MHz, CPU 50–60%. 43 fps na 1ª rodada,
  depois cai por temperatura. Turbo (A54 e 7030) dá mais fps só às vezes, sempre com mais uso de CPU.
  Leitura: em resolução baixa o quadro é limitado pela CPU (a GPU sobra até no clock mínimo, e o
  governador está certo em não subir); em Full HD é limitado pela GPU, e otimizar CPU não muda nada lá.
  O que segura o fps sustentado é o **orçamento de energia/temperatura**: o ganho tem que vir de menos
  trabalho de CPU por quadro, não de mais clock. Consequências para as frentes: F3 só gira onde a medida
  mostrar ganho, e com teto curto (giro gasta energia e esquenta); F5/F6 (menos instruções e menos falta
  de cache) passam à frente; Full HD fica para o FSR (renderizar baixo e escalar).
- **Temperatura:** cada medida começa do mesmo estado térmico (5 min parado, temperatura da bateria por
  `adb shell dumpsys battery` anotada) e registra a folga térmica (`AThermal_getThermalHeadroom`, a
  acrescentar ao `RE5_FPS_LOG` junto com o clock de cada cluster).

Toda medida anota: abertura nº, rodada nº, modo do painel, Bluetooth, área, temperatura inicial. Só se compara igual com igual,
e com cache quente (3ª abertura em diante).

F1, F2, F4 e F5 são independentes (arquivos diferentes) e podem andar em paralelo. F6 mexe no lifter
e exige o relift inteiro, então fica sozinha. Nada entra ligado por padrão sem o A/B no aparelho.
