# Resident Evil 5: Gold Edition — Recompilação Estática (`re5-recompiled`)

**Português (BR)** · [English](README.en.md)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

[![Plataforma](https://img.shields.io/badge/Plataforma-Android%20ARM64-blue.svg)](#como-instalar-android)
[![Gráficos](https://img.shields.io/badge/Gr%C3%A1ficos-Direct3D%209%20%E2%86%92%20Vulkan%20(vk2%20%2F%20DXVK)-orange.svg)](#gráficos)
[![Versão](https://img.shields.io/badge/Vers%C3%A3o-0.3-green.svg)](https://github.com/PedroCavalcanti-coder/RE5-SteamVersion-RecompAndroid/releases)
[![Licença](https://img.shields.io/badge/Licen%C3%A7a-MIT%20(ferramentas%20e%20runtime)-lightgrey.svg)](#aviso-legal)

> ### ⚠️ Antes de baixar
> **1. Só os arquivos do jogo não bastam.** Você também precisa do **executável limpo** da sua cópia (`re5dx9.clean.exe`): é dele que o jogo é
> compilado para o celular. Sem ele não dá para jogar, e este projeto não o fornece.
>
> **2. Toda versão nova do app precisa compilar o jogo de novo.** As correções ficam dentro do código compilado. Muitos usuários usavam o código
> da versão antiga no APK novo, e os erros já corrigidos continuavam. Desde a 0.3 o app recusa código de outra versão. Seus saves e os arquivos do jogo não são afetados.

Uma **recompilação estática** de *Resident Evil 5: Gold Edition* (Steam, `re5dx9.exe`, x86 PE32) para C portável,
rodando **nativamente no Android ARM64** com Vulkan — sem Wine, sem Box64, sem emulação dinâmica.

**Como funciona:** o port **usa a decompilação do executável limpo** (`re5dx9.clean.exe`, o executável da Steam sem a
camada de proteção) para fazer o APK funcionar. O executável da **sua** cópia é decompilado de x86 para C (o **jogo
decompilado**), compilado para ARM64 e ligado ao runtime deste projeto (Win32, Direct3D 9 → Vulkan, áudio, entrada).
O APK não traz o jogo decompilado: ele é gerado por você, no PC (RE5Builder) ou no próprio celular.

Baseado nas ferramentas [pcrecomp](https://github.com/sp00nznet/pcrecomp) e na arquitetura de referência do
[nfsu2-recompiled](https://github.com/codepdbh/nfsu2-recompiled).

## Roda no celular

![Resultado do benchmark do RE5 no Android (versão 0.1)](docs/media/android_dimensity7030_benchmark.webp)

▶️ **Vídeo (versão 0.1):** [docs/media/android_dimensity7030_benchmark.mp4](docs/media/android_dimensity7030_benchmark.mp4)

A imagem e o vídeo acima são da **versão 0.1** (Dimensity 7030, DXVK, 1280x720 em "Alto": média de **25,2 fps** no
benchmark do próprio jogo). A **0.2 chega a até ~2x esse fps em alguns aparelhos** (medições do autor; variam com o
aparelho, o driver e as configurações). No Galaxy A54 (Mali-G68) o benchmark passou a marcar **45 fps na área 1 e
32 fps na área 2**. O renderizador que mais dá fps é o **Vulkan 1.1 nativo (vk2)**.

O que mudou na 0.3: [notas da versão](docs/RELEASE_NOTES_0.3.md).

## Novidades da 0.2

- **Renderizador Vulkan 1.1 nativo (vk2)**: o mais rápido; com **FSR 1.0** (AMD) para renderizar em resolução menor e reescalar.
- **Fps muito maior** que a 0.1 em vários aparelhos, com opções de **limite de FPS**, **sincronia vertical** (FIFO / Mailbox /
  imediato) e **quadros em voo**.
- **Multiplayer LAN** pelo Wi-Fi (Bluetooth experimental, ainda sem teste), com ID de jogador próprio por aparelho.
- **Conquistas** (70) com a data de cada uma.
- **Mods** com ligar/desligar, **prioridade** (▲▼) e **backup** dos arquivos originais.
- **Saves**: pasta externa opcional para sincronizar e fazer backup.
- **Controles na tela** com editor de layout, vibração, suporte a controle físico.
- **Drivers de GPU customizados** (só GPU Adreno/Snapdragon), monitor de desempenho (HUD).
- **Interface em 6 idiomas** (português, inglês, espanhol, japonês, russo, chinês).
- **Instalação nova**: o APK **não leva nada do jogo**. O **jogo decompilado** é gerado a partir do **seu** executável
  limpo: **no seu PC**, com o **RE5Builder** (zip pequeno, ~35 MB, levado ao celular), ou **no próprio celular**.

## Como instalar (Android)

Você precisa de **uma cópia sua, legítima, do *Resident Evil 5: Gold Edition* (Steam)**. Este projeto não distribui
nenhum arquivo do jogo.

**Requisitos**

| | |
|---|---|
| Celular | Android 10+ (API 29), ARM64, GPU com Vulkan, ~12 GB livres (jogo 8,5 GB + mods + backup) |
| PC | Windows 10/11 x64, ~4 GB livres, ~15–25 min (a primeira vez; depois o catálogo fica em cache) |
| Do jogo | a pasta **`nativePC_MT`** e o **`re5dx9.clean.exe`**: o executável do jogo **sem a camada de proteção da Steam**, de uma cópia sua (build de 13/02/2023; SHA-256 `4534003f…a4036`). Este projeto **não fornece nem ensina** a obtê-lo. Outras versões são aceitas com um aviso, sem garantia. |

**Passo a passo**

1. Baixe na página de [**Releases**](https://github.com/PedroCavalcanti-coder/RE5-SteamVersion-RecompAndroid/releases) da versão 0.3: **`re5_port_0.3.apk`** e **`RE5Builder_0.3_windows-x64.zip`**.
2. **No PC:** extraia o zip do RE5Builder (mantenha a pasta inteira) e abra **`RE5Builder.exe`**.
   - Em "1", escolha o `re5dx9.clean.exe` (ou a pasta que o tem).
   - Em "2", escolha onde salvar o `RE5-jogo-decompilado.zip`.
   - Clique em **Decompilar o jogo** e espere (~15–25 min). O programa não altera os seus arquivos e apaga os temporários no fim.
   - O Windows pode mostrar o aviso de "editor desconhecido" (o programa não é assinado): *Mais informações → Executar assim mesmo*.
3. **No celular:** instale o `re5_port_0.3.apk` (permita instalar de fonte desconhecida) e abra o app.
4. Em **Instalar o jogo**, escolha o `.zip` ou `.rar` da pasta do jogo (precisa conter `nativePC_MT`). Aguarde a extração.
5. Copie o `RE5-jogo-decompilado.zip` para o celular. No card **Jogo decompilado**, toque em **Escolher o zip do jogo decompilado…** e escolha-o.
   O card mostra **Pronto** quando o jogo decompilado casa com o executável.
6. Toque em **JOGAR**.

> **Atualizou o app?** Compile o jogo de novo (no celular ou no RE5Builder da mesma versão). O app avisa e bloqueia o JOGAR enquanto o código for de outra versão.

**RecompLauncher (opcional, só Windows):** o RE5Builder já vem com o `recomplauncher.json`. No [RecompLauncher](https://recomplauncher.com),
instale este projeto, escolha o seu `re5dx9.clean.exe` e toque em Play: o RE5Builder abre com ele escolhido e o `RE5-jogo-decompilado.zip` cai na pasta
*Open the generated code folder*. Isso decompila o jogo **para o app Android**; o jogo nativo de PC ainda não faz parte do release. Não há suporte a Linux nem Mac.

**Dicas**

- Samsung: adicione o app ao **Game Launcher** e ponha o Game Booster em *Desempenho*.
- Nas primeiras 2–3 aberturas o fps ainda sobe (caches de shaders e texturas).
- Sem melhora de fps? Em **Configurações → Gráficos**: renderizador **vk2**, resolução interna menor ou **FSR**.
- Preso em 60 fps? Teste **Sincronia vertical (vk2) → Mailbox** (pode travar o quadro em alguns aparelhos).

## Como adicionar mods

Mods de dados (arquivos que trocam dados em `nativePC_MT`) funcionam. Mods que alteram o executável ou injetam código
(DLL, `.asi`, trainers) **não** funcionam: o executável é código recompilado.

1. Um mod é um **`.zip` ou `.rar`** com a pasta **`nativePC_MT`** dentro (imita a pasta do jogo).
   Um `mod.json` opcional (`{"descricao": "...", "autores": "..."}`) aparece no app.
2. No app: **Configurações → Mods → Adicionar mod** e escolha o arquivo. Ele é copiado para a pasta de mods.
3. Ligue a **chave** do mod. O app copia os arquivos dele para o jogo e guarda **backup** dos originais; ao desligar, os originais voltam.
4. Dois mods com o mesmo arquivo: vale o que está **mais acima**. Use **▲ e ▼** para mudar a prioridade; ✕ remove o mod.
5. Espaço: cada mod ocupa a cópia dele mais o backup do que troca (os dois mods de tradução e dublagem usam ~2,4 GB).
   Ligar e desligar o mesmo mod **não** faz o tamanho crescer.
6. Também dá para copiar a pasta do mod direto para `Android/data/com.re5.recompiled/files/game/mods/<nome>/nativePC_MT/`.

## Multiplayer LAN

Os aparelhos precisam estar na **mesma rede Wi-Fi**. Um cria a sala e os outros procuram. Cada instalação tem um **ID de
jogador próprio e fixo** (o save fica ligado a ele). O Bluetooth é experimental e ainda não foi testado.

## Estado e limitações

**Versão 0.3 (alfa).** Jogável do início ao fim em vários aparelhos, mas com limitações reais:

- Driver de GPU customizado: só para **Adreno**. Driver Turnip numa GPU **Mali** não funciona (o app recusa).
- GPU **Mali** pode ficar presa em 60 fps (sincronia vertical); no **Snapdragon + DXVK** personagens podem aparecer em T-pose com o driver de fábrica.
- Voltar do segundo plano durante o jogo pode causar problemas em alguns aparelhos.
- O APK é assinado com a chave de **debug**.
- **Windows nativo** não faz parte do release 0.3: compile a partir do código-fonte (veja [Compilar](#compilar)).

Detalhes, números e evidências: [docs/STATUS.md](docs/STATUS.md).

## Gráficos

- **vk2**: backend Vulkan 1.1 nativo do projeto (Direct3D 9 → Vulkan), o mais rápido; suporta FSR 1.0.
- **DXVK** (padrão de compatibilidade): Direct3D 9 → Vulkan (porta 1.9.2b nativa no Android).

Com **Adreno**, importe o ZIP do driver em **Configurações → Gráficos → Driver Vulkan customizado → Importar .zip…**.
O menu **Mods** é para arquivos do jogo. Se você baixou o driver pelo [Driver Driver](https://github.com/chosen-man/driver-driver/blob/main/docs/start/pt-BR.md) e escolheu Downloads,
procure a pasta do criador dentro de `Driver Driver`. Selecione o ZIP sem extrair e confira o nome do driver.
A troca vale na próxima vez que abrir o jogo. Para desfazer, escolha **Sistema (padrão)**. Nunca use Turnip em uma GPU Mali.

## Créditos

- **Tradução e dublagem em português do Brasil** — pacote *"Tradução e Dublagem do Resident Evil 5 Gold Edition"*,
  da **Central de Traduções** (trabalho de fãs, não distribuído aqui): administração MJay e WannaNowProductions;
  tradução e revisão MJay; dublagem com vozes originais dubladas por IA; edição gráfica MJay e TyAgO-ExTrEmE;
  testes MJay, TyAgO-ExTrEmE e WannaNowProductions; ferramentas MJay, ElevenLabs e Rask; instalador Brtraducoes (RevolutionJTG) e TyAgO-ExTrEmE.
- Projetos abertos usados: DXVK, SDL2, FAudio, FFmpeg, Dear ImGui, sse2neon, libadrenotools, capstone, pefile
  (licenças completas em [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt) e no app, em *Agradecimentos → Licenças*).
- *Resident Evil 5* é obra e marca da Capcom.

## Compilar

Requisitos: CMake 3.22+, Ninja, Python 3.11+, MinGW-w64/Clang (Windows) ou Android NDK r27 e Gradle (Android).
O executável de entrada (`re5dx9.clean.exe`) deve ser fornecido por quem tem o jogo, em `bin_input/`.

```bash
pip install -r scripts/requirements.txt
python scripts/doctor.py                       # o ambiente está pronto?
python scripts/recon.py --all                  # portão: o executável é traduzível?
python scripts/run_lift.py catalog && python scripts/run_lift.py lift
cmake --preset windows-x64 && cmake --build build/windows-x64
```

O RE5Builder (PC) e o SDK pré-compilado: `scripts/make_sdk.py` e `scripts/build_exe.py`; o núcleo é `scripts/pc_builder.py`.

## Estrutura do repositório

```text
scripts/      pipeline (recon, lift), RE5Builder (pc_builder, pc_launcher, make_sdk, build_exe), medições Android
config/       configuração, builds conhecidos, overrides/hooks
runtime/      memória do guest, dispatch, thunks, carregador PE, threads, VFS, HLE Win32, ponte D3D9, vk2
generated/    código C gerado pelo tradutor (generated/src nunca é commitado)
android/      app Android: launcher, controles, HUD, configurações, mods (6 idiomas)
tests/        testes unitários em C, PE32 sintético de ponta a ponta, testes em Python
tools/        pcrecomp (tradutor vendorizado)
docs/         plano, estado, arquitetura (em português)
```

## Aviso legal

Este é um projeto de fãs, **sem ligação com a Capcom**, e **não distribui arquivos do jogo, nem código derivado dele**.
O APK e o RE5Builder não contêm nada do jogo: o jogo decompilado é gerado por quem tem uma cópia legítima, no PC ou no
celular, a partir do executável limpo dela, e nunca é publicado. Todo o conteúdo original do jogo deve vir de uma cópia legalmente adquirida de
*Resident Evil 5*. *Resident Evil* é marca da **Capcom Co., Ltd.** O código deste repositório (ferramentas e runtime
de compatibilidade) está sob a licença MIT.
