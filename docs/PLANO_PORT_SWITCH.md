# Plano: port nativo do RE5 de Switch para Android (e um método para outros jogos de Switch)

Projeto novo. Do `re5-recompiled` vem o que não depende do executável do PC (Vulkan, app Android, mods,
conquistas, LAN); o núcleo (carregar e rodar o jogo) é novo. Primeiro objetivo: **o jogo rodando com som e
controle no celular**. Tudo o mais vem depois.

## 1. Por que mudar, e o que muda

No port de PC, o executável x86 vira C e roda no ARM: cada instrução do jogo custa várias no celular, e o
limite de fps no A54 ficou na CPU (e no calor). A versão de Switch já é **código ARM64**, o mesmo que o
celular roda. Não há instrução para traduzir: o custo de CPU passa a ser o do jogo, como no Switch.

O que sobra para fazer é o que o Switch dá ao jogo: o sistema (`nn::*` do SDK da Nintendo), a GPU (API
**NVN** e shaders Maxwell), áudio, entrada e arquivos.

## 2. As referências e o que tirar de cada uma

| Projeto | Jogo / alvo | Como roda a CPU | Sistema | GPU | Licença |
| --- | --- | --- | --- | --- | --- |
| [re6-recomp](https://github.com/MithrandirTheBrave/re6-recomp) | RE6 (Switch, MT Framework) → Android arm64 | **nativo**: carregador de NSO (`runtime/src/loader`, `nso.cpp`) mapeia, reloca e liga os imports | `libnnsdk.so` escrita do zero (`os*.cpp`, `fs.cpp`, `hid.cpp`, `audio.cpp` com AAudio, `movie.cpp` com MediaCodec, `ldn.cpp`, `socket.cpp`) | NVN reimplementada em Vulkan (`runtime/src/nnsdk/nvn`); shaders Maxwell → SPIR-V pelo recompilador do **Eden**; cache `spirv.bin` | GPL-3.0+ |
| [LASRecomp](https://github.com/peiikai/LASRecomp) | Link's Awakening (Switch) → Win/Linux/Mac/Android/iOS | **recompilação estática** AArch64 → C (`tools/gen.py`, `lifter.py`, `simd_c.py`), chamadas indiretas por `runtime/dispatch.c` | HLE: `runtime/kernel.c` (threads do host), `runtime/services/`, `runtime/hle/` | NVN HLE gravando listas (`runtime/nvn/cmdbuf.c`), fila de render própria, Vulkan e Metal; tradutor de shader próprio | MIT |
| Zelda64Recomp + N64Recomp + N64ModernRuntime | N64 → PC | estática MIPS → C (config em TOML) | `ultramodern` (reimplementa a libultra) + `librecomp` | RT64 | GPL-3.0 / MIT |

O que todos têm em comum, e vira o **método** deste projeto:

1. O jogador traz o próprio dump; o programa confere o **build ID** antes de qualquer coisa.
2. O código do jogo nunca é distribuído: ou roda o binário do jogador (re6), ou ele é gerado na máquina
   dele (LASRecomp, N64Recomp).
3. **HLE do SDK, não emulação do kernel**: threads do jogo são threads do sistema, sem escalonador emulado.
4. A GPU do console é gravada em listas de comandos e reproduzida em Vulkan; shaders do console viram SPIR-V
   e ficam em cache.
5. Correções por endereço, sempre conferindo a instrução original antes de mexer (nada de patch às cegas).
6. Endereço de crash volta a nome (`main+0x...` → símbolo).

**Decisão (CPU): execução nativa, como o re6.** No Android ARM64 é o caminho com menor custo de CPU, que é o
motivo de todo o projeto. Recompilação estática (LASRecomp) só faria sentido para levar o jogo a PC x86; fica
como caminho opcional do método (etapa 10), usando a mesma camada de sistema.

**Decisão (licença): GPL-3.0.** Reaproveitar o re6-recomp e o recompilador de shaders do Eden obriga a GPL.
O código do `re5-recompiled` é seu e pode ir junto. SDL2, FAudio e DXVK (zlib) são compatíveis, e o Recomp
Achievements permite uso em jogo GPL.

**Primeira coisa a medir (etapa 1):** quanto da `libnnsdk.so` do re6 serve para o RE5. Os dois são ports da
Capcom de 2019 na mesma engine; se os imports forem quase os mesmos, o RE5 começa como "re6-recomp com outro
jogo" e boa parte das etapas 2–5 encolhe.

## 3. Correções ao plano rascunhado

- **NVN não é traduzida chamada a chamada no Vulkan aberto.** O jogo pega as funções da NVN por
  `nvnBootstrapLoader("nvn...")`. Basta responder essa busca com as nossas funções. Elas gravam comandos e
  um executor os passa ao Vulkan (como `cmdbuf.cpp` + `executor.cpp` do re6).
- **Os shaders não são convertidos offline no repositório**: eles vêm do jogo do jogador. Convertem-se no
  primeiro uso (ou numa etapa de preparação no aparelho) e ficam em cache.
- **Do `vk2` aproveita-se o lado Vulkan, não o tradutor**: dispositivo, swapchain, thread de apresentação,
  FSR, cache de pipelines, manifesto de pré-compilação, ETC2. O tradutor de shader SM3 e a camada D3D9 não
  servem (o Switch não usa D3D9). A **DXVK não entra**.
- **Texturas**: o Switch usa layout *block-linear* (precisa "desembaralhar") e formatos ASTC e BCn. A Mali e
  a Adreno leem ASTC em hardware. BC1–BC3 na Mali passam pelo transcodificador ETC2 que já existe; BC4, BC5
  e BC7 são trabalho novo.
- **Memória executável**: mapear RW, aplicar relocações e patches, depois `mprotect` para R-X. Nada fica
  W+X.
- **Pontos que quebram código nativo** (o re6 resolve na carga): instrução `svc`, leitura de
  `tpidrro_el0` (TLS do Switch; colide com o canário de pilha do Bionic em TP+40) e leitura dos contadores
  do processador.
- **Multiplayer**: no Switch o co-op local é `nn::ldn` (rede local sem fio). Vira UDP na LAN, reaproveitando
  a descoberta e o pareamento do `steam_lan` antigo.

## 4. Estrutura do repositório novo

```text
nxport/                       núcleo reaproveitável (nenhum código de jogo)
  loader/                     NSO/NRO: mapa, relocações, imports, patches de svc/TLS/contadores
  kernel/                     threads, sincronização, memória, tempo
  nnsdk/                      HLE do SDK: os, fs, hid, audio, settings, account, time, ldn, socket...
  nvn/                        NVN → Vulkan: objetos, gravação, executor, texturas, memória
  shader/                     Maxwell → SPIR-V (recompilador do Eden) + cache
  vk/                         vindo do vk2: contexto, swapchain, present, FSR, pipeline cache, ETC2
  audio/  input/  net/        AAudio/Oboe, mapeamento de controles, sockets/LDN
games/
  re5/                        build IDs aceitos, patches por endereço, HLE só deste jogo, conquistas
android/                      app: launcher, importação do dump, controles na tela, mods, configurações
tools/                        nso2elf, lista de imports, cobertura do SDK, símbolos de crash, conferência de dump
docs/  tests/
```

Regra: tudo em `nxport/` serve a qualquer jogo. O que só vale para o RE5 fica em `games/re5/`. Um segundo jogo
é uma pasta nova em `games/`.

## 5. Etapas

Cada etapa termina num **portão**: o critério medido que libera a próxima. Mantém-se o princípio que deu certo
no port de PC: **falhar alto**. Import sem implementação aborta com o nome; nada de stub que "retorna 0" para
avançar.

### Etapa 0 — Repositório e ferramentas
- Repositório novo (GPL-3.0), estrutura acima, CMake + NDK r27, CI que gera um APK vazio.
- Trazer do `re5-recompiled` (cópia, sem histórico): app Android (launcher, extração, i18n, configurações,
  controles na tela), `vk2` (só o lado Vulkan), Recomp Achievements, mods por pasta, `doctor.py`.
- **Portão:** o APK vazio instala, abre e mostra o launcher no A54.

### Etapa 1 — Dump e análise
- Extrair do jogo do usuário, com as chaves do próprio console (Eden: *Dump ExeFS* e *Dump RomFS*):
  `exefs/` (`main`, `main.npdm`, `rtld`, `sdk`, `subsdk*`) e `romfs/`.
- Anotar a versão e o **build ID** do `main` (vai para `games/re5/`).
- `tools/`: NSO → ELF e lista de **imports** de `main` e `subsdk*` (os símbolos `nn::*` e `nvn*` vêm com
  nome).
- Comparar essa lista com o que a `libnnsdk.so` do re6 já implementa. Sai uma **planilha de cobertura**:
  implementado no re6 / igual ao RE6 / falta.
- **Portão:** `imports.csv` com a cobertura em %, e a decisão "fork do re6" ou "base própria com partes do re6"
  escrita em `docs/`.

### Etapa 2 — Carregar e iniciar, sem imagem
- Loader de NSO: segmentos, `.rela.dyn` e `.rela.plt`, ligação dos imports na ordem do re6
  (`libnnsdk` → Bionic/compiler-rt/libc++abi → dados do SDK → stub que aborta com o nome).
- TLS, patch de `svc` e dos contadores, pilha das threads, entrada do `main`.
- HLE mínimo: `nn::os` (threads, mutex, eventos, semáforos, memória e heap), `nn::fs` (`rom:` e `save:` em
  pastas do Android), `nn::init`, `nn::time`, `nn::settings`, `nn::account`.
- Log de cada import chamado na primeira vez (ajuda a ordenar o trabalho).
- **Portão:** o jogo passa pela inicialização da MT Framework, lê arquivos do `romfs` e chega às primeiras
  chamadas da NVN. Nenhum aborto em 30 s; o log lista os imports usados.

### Etapa 3 — NVN em Vulkan até a primeira imagem
- `nvnBootstrapLoader` e a tabela de funções; device, queue, memory pools (memória unificada), buffers.
- Janela e apresentação na swapchain do `vk`, com a thread de apresentação do `vk2`.
- Texturas: *block-linear*, ASTC nativo, BC1–BC3 → ETC2 na Mali.
- Command buffers: gravar, executar em Vulkan, sincronizar (fences e sync do NVN).
- Shaders: programa NVN → Maxwell → SPIR-V (Eden) → pipeline, com cache em disco desde o início.
- **Portão:** o logo da Capcom e o menu principal aparecem certos no A54 e num Adreno.

### Etapa 4 — Som e vídeos
- `nn::audio` (AudioRenderer): mixer e efeitos, saída em AAudio/Oboe. Referências: `audio.cpp` do re6 e o
  renderer do Ryujinx (MIT) usado no LASRecomp.
- Vídeos do jogo: MediaCodec, com FFmpeg de reserva (`movie.cpp` do re6).
- **Portão:** o menu toca música e efeitos sem estalos; o vídeo de abertura roda com som.

### Etapa 5 — Controles e o jogo inteiro rodando
- `nn::hid`: controle físico do Android → Npad; controles na tela do app antigo → Npad; vibração.
- Saves em pasta do Android (`save:`), com o mesmo formato do Switch.
- **Portão (marco principal): começar um jogo novo e jogar o capítulo 1-1 inteiro, com som, controle e
  save, sem crash.**

### Etapa 6 — Estabilidade e desempenho
- Jogar 1-1 → 2-1 sem crash; símbolos de crash (`main+0x...`); testes de regressão das partes do `nxport`.
- Medidas no A54 com as ferramentas de antes (fps, uso de CPU por núcleo, clock, temperatura; Perfetto).
- Pré-compilação dos shaders na carga (o manifesto do `vk2`), FSR, resolução interna, limite de fps.
- **Portão:** capítulo 1-1 com média ≥ 45 fps no A54 em resolução escalada, CPU dos núcleos grandes abaixo de
  60%, sem *throttling* depois de 15 min.

### Etapa 7 — App completo
- Importar o dump (pasta ou zip) e conferir build ID e arquivos-chave antes de aceitar.
- Configurações (renderizador, resolução, fps, FSR, vsync, taxa da tela), idiomas, drivers de GPU.
- Saves: pasta externa opcional; *save door* do RecompLauncher.
- **Portão:** um usuário novo instala, importa o dump e joga sem tocar em arquivo nenhum.

### Etapa 8 — Recursos do port antigo
- **Mods**: sobreposição de arquivos do `romfs` (os `.arc` da MT Framework), ligar/desligar, prioridade,
  backup (o sistema de antes).
- **Conquistas**: o Switch não tem conquistas. Achar no código do jogo os pontos de cada uma (fim de
  capítulo, rank, etc.) e disparar eventos do Recomp Achievements. Repetir a lista de 70 do PC onde der.
- **Multiplayer local**: `nn::ldn` → UDP na LAN, com a descoberta e o pareamento do `steam_lan`.
- **Giroscópio**: `nn::hid` six-axis → sensores do celular (mira por movimento).

### Etapa 9 — Método para outros jogos
- Separar de vez `nxport/` (biblioteca) e `games/<jogo>/` (módulo).
- `docs/NOVO_JOGO.md`: dump → imports → cobertura → patches → portões 2 a 5.
- Provar com um segundo jogo da mesma engine (RE6, RE4 ou outro da Capcom em MT Framework). Depois, um de
  outra engine.

### Etapa 10 (opcional) — PC
- Para rodar em PC x86, recompilação estática do ARM64 para C no estilo LASRecomp, usando o mesmo
  `nxport/nnsdk` e `nxport/nvn`. Só depois da etapa 9.

## 6. O que vem do `re5-recompiled`

| Vem | Não vem |
| --- | --- |
| App Android (launcher, extração, i18n, configurações, controles na tela, aviso de conquistas) | Lifter x86 (`tools/pcrecomp`), código gerado, catálogo |
| `vk2`: contexto, swapchain, thread de apresentação, FSR, pipeline cache, manifesto, ETC2, `vk2_present_mode.h` | Tradutor SM3 → SPIR-V, camada D3D9, DXVK |
| Recomp Achievements, mods por pasta, `steam_lan` (descoberta/pareamento) | HLE Win32 (`kernel32`, `user32`...), `steam_api` |
| Medição no aparelho (`android_rotation_probe.py`, perf/Perfetto, notas do A54) | RE5Builder e SDK do PC |

## 7. Riscos

- **Versão do jogo**: patches e endereços valem para um build ID. Aceitar só os conferidos.
- **Shaders**: o recompilador do Eden é grande e acompanha o Eden; fixar uma versão e isolar atrás de uma
  interface.
- **Texturas BC4/BC5/BC7 na Mali**: sem suporte em hardware; transcodificar custa CPU na carga (usar cache).
- **Calor no A54**: o teto térmico vai continuar limitando; medir sempre com o aparelho frio.
- **Legal**: nunca distribuir chaves, dumps, shaders convertidos nem caches gerados do jogo.
