# Geração de quadros no vk2 (LSFG 3.1 com a Lossless.dll do jogador) — 24/12/2026

Um quadro novo entre dois reais. **Protótipo funcionando no PC, sem o jogo; compila no Android; nunca rodou num celular.** Desligado por
padrão. A `Lossless.dll`, os shaders dela e o SPIR-V convertido são de terceiros: nunca no git, no APK, em pacote ou em relatório.

## Viabilidade

| Pergunta | Resposta |
|---|---|
| Licença do lsfg-vk | v1.0.0: **MIT**. v2: GPLv3 e, desde 27/08/2026, **CC BY-NC-ND 4.0 (proíbe derivados)**; o autor reclama de forks feitos com IA. Só a v1 serviu de referência; nada da v2 foi lido. Aviso em `third_party/LICENSES-framegen.md` |
| Conversor DXBC | O da DXVK é livre (zlib), mas é C++ e pede recursos de Vulkan mais novos. Fizemos um próprio em C (`vk2_fg_dxbc.c`), só com as instruções usadas |
| Já existe em Android? | Sim: Eden, GameNative, WinNative, LSFG-Android. Nenhuma página lida traz custo em ms na Mali |
| A DLL deste PC | Lossless Scaling, `Lossless.dll` 3.3.0.0: tem os 48 shaders do LSFG 3.1 (recursos 255 a 302). Os do LSFG 4.0 parecem ser 401 a 432 (não usados) |
| Vulkan | 1.1 basta, sem extensão. O lsfg-vk v1 pedia 1.3 + `robustness2` |

Requisitos contra as GPUs (vulkan.gpuinfo.org: relatório 54226 = SM-A546E, driver 38.1.0; G610 pelos relatórios 52445 e 52566, de aparelhos
**Huawei**: o do Dimensity 7030 não foi achado):

| | A cadeia usa | Mali-G68 | Mali-G610 |
|---|---|---|---|
| Invocações por grupo | 1024 | **512** | 1024 |
| Imagens de escrita por estágio | 7 | 500.000 | 500.000 |
| Memória de grupo | 4 KB | 32 KB | 32 KB |
| R8 gravável | sim (senão RGBA8) | sim | sim |
| float16 | opcional | sim | sim |
| Subgrupos | não usa | | |

O limite de 512 seria um bloqueio no A54. O tradutor divide o grupo: cada invocação faz o papel de 2 threads, trecho a trecho entre barreiras.
Imagem igual byte a byte com 1024, 512 e 128 (Intel UHD e RTX 4050).

## Medido (PC, `tools/framegen/fg_bench`, cena sintética com quadro do meio verdadeiro)

GPU por quadro real, modo desempenho, salvo indicação:

| Quadro | Fluxo | Intel UHD | RTX 4050 | PSNR do gerado |
|---|---|---:|---:|---:|
| 640x360 | 0,75 (padrão) | 1,5 ms (1,7 com limite de 512) | 0,20 ms | 40,7 dB |
| 640x360 | 0,50 | 1,2 ms | 0,18 ms | 39,2 dB |
| 640x360 | 0,50, qualidade | 3,4 ms | 0,25 ms | 38,9 dB (sem as correções de borda e HUD) |
| 1280x720 | 0,375 (padrão) | 1,9 ms | — | 41,0 dB |

Para comparar: repetir o quadro anterior dá 24,7 dB e a média dos dois, 27,8 dB. O modo qualidade custou 2 a 3x na Intel sem ganho claro aqui.
A cena é sintética: não prova como fica o RE5.

Present de verdade, sem o jogo (`fg_present`): 62,6 reais/s viraram 124,8 mostrados/s, espaços de 7,1 e 8,9 ms. Com a GPU no limite, na RTX,
os reais caíram de ~97 para ~91 (-7%, três pares), mais do que os 0,2 ms da bancada explicam. Na Intel o fps oscilou demais para medir custo.

## Estimativa para os celulares (NÃO medida)

Escala a partir da Intel e do piso de leitura de textura. Serve para decidir se vale testar, não como promessa.

| | Hoje | Custo estimado | Reais com geração | Mostrados |
|---|---|---|---|---|
| A54, 360p | 52 / 57 / 49 | 2 a 6 ms | ~40-47 / 43-51 / 38-45 | ~75-100 |
| 7030, 360p | 90 / 61 / 62 | 1 a 3 ms | 90 (não gera, já perto da tela) / ~52-57 / 52-58 | 90 / ~105-115 |
| 7030, 720p alto | 41 / 46 / 37 | 1,5 a 5 ms | ~34-39 / 37-43 / 31-35 | ~62-86 |

**O ganho some no A54?** Pela estimativa, não: a imagem fica bem mais fluida. Mas o A54 é limitado pela GPU, então **os quadros reais caem**
(~8 a 24%), o controle responde pior (menos reais e meio intervalo de atraso, ~10 ms) e o aparelho esquenta mais. O clock da GPU dele cai com o
calor (já visto a 221-351 MHz); nesse estado o custo pode passar do dobro. Medir antes de oferecer ao jogador.

## Como funciona

- `vk2_fg_dll.c` lê o PE (nunca executa a DLL); `vk2_fg_dxbc.c` traduz; `vk2_fg_graph.c` roda a cadeia (101 dispatches, 47 barreiras);
  `vk2_fg_pace.h` decide quando gerar e mostrar; `vk2_framegen.c` liga ao Present.
- A thread própria espera a GPU, mostra o gerado e, meio intervalo depois, o real. O passo de tempo do jogo não muda. Até 1 quadro fica na fila
  para a GPU não parar; a swapchain pede 8 imagens.
- Não gera quando não cabe na tela (acima de ~70 fps em 120 Hz), abaixo de ~18 fps ou nos 2 primeiros quadros depois de uma parada.
- Não há cache de SPIR-V: converter os 48 shaders levou 0,1 s no PC, e o que demora fica no cache de pipelines do vk2.

| Variável | Efeito |
|---|---|
| `RE5VK2_FRAMEGEN=1` | liga |
| `RE5VK2_FRAMEGEN_DLL=<arquivo>` | a DLL do jogador; sem ela o jogo para com a explicação |
| `RE5VK2_FRAMEGEN_FLOW=0.25..1` | resolução do movimento (padrão: ~270 linhas) |
| `RE5VK2_FRAMEGEN_QUALITY=1` | modo qualidade |
| `RE5VK2_FRAMEGEN_FP16=0` | sem precisão de 16 bits (diagnóstico) |

Com a geração ligada, o Android pede a taxa máxima da tela. O log traz "geração de quadros: X reais/s + Y gerados/s; espaço ..." a cada 10 s.

## HUD e textos

- O movimento arrasta a beirada do HUD com a cena de trás. `shaders/fg_still.comp` devolve o que está igual nos dois quadros reais: HUD
  opaco parado sai limpo. HUD **transparente** sobre cena em movimento e números que mudam ainda podem borrar.
- Interpolar antes do HUD seria melhor, mas exige achar em `vk2_draw.c` onde o jogo começa a desenhá-lo e redesenhá-lo por cima dos dois
  quadros. Não foi feito nem investigado (outra sessão mexe nesse arquivo).

## Falta

1. **Medir na GPU dos dois celulares, sem o jogo:** `tools/framegen/rodar.sh <NDK> <serial> <Lossless.dll>` (envia a DLL e apaga no fim).
2. Jogar com ela: fps, ritmo, calor, cortes de câmera, HUD. Pelo `re5_env.txt`, sem mudar o launcher.
3. Não testado: caminho sem `TRANSFER_DST` na swapchain (Adreno), segundo plano no Android, co-op com HUD, camadas de validação do Vulkan.
4. Tela no launcher, só se 1 e 2 aprovarem. Em Configurações > Gráficos, um cartão "Geração de quadros (experimental)":
   - botão "Escolher Lossless.dll" (`ACTION_OPEN_DOCUMENT`): copia para `filesDir/framegen/` (área privada, fora da pasta do jogo e de backups),
     confere se é a DLL e mostra "pronta" ou o motivo; botão "Remover";
   - chave liga/desliga, só ativa com a DLL e o renderizador Vulkan 1.1; movimento Leve (0,5) / Normal (automático) / Nítido (1,0);
   - texto: precisa da cópia comprada do Lossless Scaling; deixa mais fluido, mas gasta GPU e aumenta um pouco o atraso do controle.
