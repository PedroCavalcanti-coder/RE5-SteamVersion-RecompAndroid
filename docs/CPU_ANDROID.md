# CPU no Android: o que mudou, o que foi medido e o que falta (24/12/2026)

Ramo `claude/cpu-android-5b08d6`, sobre o 0.2.3-t11. **Nada disto rodou num celular ainda.** O código traduzido é
o mesmo (`src_android_g6`): não precisa de lift novo, só de recompilar (o `cpu.h` ganhou dois campos no fim).

## De onde vem o peso

| Peso | Fonte |
|---|---|
| `SetEvent` acordando os 7 workers: 13,5% da CPU ativa da principal, cena pesada | `simpleperf`, A54, 22/12 |
| Principal esperando o fim do lote (`0x0042755B`): ~29% do tempo | A54, 23/11 (DXVK) |
| 3,4 milhões de chamadas indiretas/s na média, 6,3 milhões nos trechos a ~40 fps; 1,1-1,4 milhão de imports/s | log do `RE5_FPS_LOG`, A54, 23/12 (`work/rodada_a54_1`) |
| Consulta de TLS no bionic (`tlsdesc_resolver_dynamic`): 1,4-4,5% de cada thread | `simpleperf`, A54, 23/11 |
| Trava global do HLE: `lock_ms` ~50/s nos trechos a ~40 fps, quase tudo da própria medição | o mesmo log de 23/12 |

## O que foi feito

| Mudança | Chave (volta ao antigo) | Prova no log |
|---|---|---|
| Workers: acorda só quem tem job; dispensa quem não começou | `RE5_JOB_WAKE=0` | `job system em uso: 2000 lotes, por lote X workers do jogo, Y acordados, Z dispensados` |
| Thread e trilha lidas da CPU do jogo, sem TLS | `RE5_CPU_LOCAL=0` | `thread e trilha lidas da CPU do jogo` |
| Funções curtas do Windows sem a contabilidade do thunk | `RE5_THUNK_FAST=0` | `atalho das funções curtas do Windows: em uso` |
| Código quente em ordem de calor, dispatch na frente | `-DRE5_ANDROID_HOT_LAYOUT=OFF` | seção `.text_hot` no `.so` |
| PGO do Clang pronto para treinar | `-DRE5_PGO=off` (padrão) | `compilado com o perfil <hash>` |

Opcionais, desligados porque perderam no PC: `RE5_JOB_FAN=2` (despertar em árvore), `RE5_WAITALL_LAZY=1`
(o lote de modo fixo demora 15-30% mais).

O `RE5_FPS_LOG=1`, o `RE5_PROFILE` e o `RE5_API_PROF` desligam o atalho das funções curtas: o log diz "em uso" na
partida, mas com o `RE5_FPS_LOG` ele não vale. **Medir fps sem o `RE5_FPS_LOG`.**

## Medido no PC (i7-13620H, `test_job_system`, mediana de 5 rodadas intercaladas, outra compilação rodando junto)

| | antes | depois |
|---|---:|---:|
| lote de 2 jobs vazios | 38,7 µs | **2,1 µs** |
| lote de 3 jobs curtos | 44,0 µs | **9,5 µs** |
| lote de 16 jobs curtos | 53,4 µs | 47,0 µs (perto do ruído) |
| lote de 40 jobs médios | 636 µs | 720 µs (inconclusivo: em outra série de 4 foi 738 -> 613) |
| lote de 8 jobs, modo fixo | 58,5 µs | 58,3 µs |
| `GetCurrentThreadId` / `TlsGetValue` / `InterlockedIncrement` | 29 / 37 / 34 ns | 10 / 12 / 17 ns |

No `libre5.so`, o caminho comum do `dispatch_ic` caiu de 36 instruções mais a consulta de TLS para 20, sem pilha.
**Não se sabe quantos jobs os lotes do jogo têm**: a linha "job system em uso" do log responde. Com lotes grandes o
ganho dos workers é pequeno; com lotes pequenos, grande.

## Medir no aparelho sem abrir o jogo (~1 minuto)

    ninja -C build/android test_job_system
    scripts/teste_jobs_android.sh build/android/test_job_system <serial>

Roda o estresse (nenhum sinal perdido no ARM) e dá µs por lote e ns por chamada, no jeito antigo e no novo.
**Rodar antes de instalar o APK**: é a prova que falta de que a sincronização nova está certa num ARM de verdade.

## PGO: o que falta é o treino

Passo a passo no começo de `scripts/pgo_android.py`.

## Avaliado e não feito

- **Direct3D fora da trava global:** o teto é pequeno. As funções do Windows mais chamadas já não a usam, e o log do
  A54 mostra pouca espera. Risco de impasse com o `Present` maior que o ganho.
- **LSE:** já está no `.so` (`__aarch64_*`, detecção em tempo de execução). `-mcpu`/`-mtune`/`-march`: já medidos sem ganho.
- **Funções em C nativo:** o Clang já deixa bons os laços quentes. `0x0049FE90` (áudio, 1,4% das amostras no PC) tem 29
  instruções por volta; à mão seriam ~18, menos de 0,5% da CPU. `0x004A1E90` já sai em NEON.
- **Cola dos registradores:** sem motivo novo para o ARM ser diferente do PC, onde empatou. Só com perfil do A54 em mãos.
- **vk2 (outra sessão):** `v_SetStreamSource` pega a trava do device mesmo quando nada muda (128 mil chamadas/s no A54).
