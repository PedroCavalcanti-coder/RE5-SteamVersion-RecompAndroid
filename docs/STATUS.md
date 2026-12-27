# Status

Só é marcado como feito o que tem evidência. Plano completo:
[`PLANO_DO_PROJETO.md`](PLANO_DO_PROJETO.md).

## 2026-10-20 (2ª sessão) — binário limpo refeito no OEP; CRT e WinMain rodam até a janela

O `re5.exe` da sessão anterior "abria e fechava" porque o `re5dx9.clean.exe` era
inválido como entrada: entry point forçado em `0x00401000` (primeiro byte do
`.text`, não o OEP), diretório de imports zerado e `.data` despejado com o jogo já
rodando (F11). O runtime chamava uma função qualquer, ela retornava 0 e o processo
saía. As afirmações "OEP 0x00E4A000", "735 IAT entries" e "roda o entry point com
sucesso" da versão anterior deste arquivo não tinham evidência e estavam erradas.

| Etapa / marco | Estado | Evidência |
|---|---|---|
| **Fase 0** fundação | **FEITO** | `ctest` (Windows, MinGW GCC 15): guest_memory, handle_table, dispatch, kernel32 passam; `python_pipeline` passa com o Python 3.11 (17 testes; ver lacunas) |
| **V0** varredura Ghidra (prep.) | **FEITO** | Projeto oficial `work/ghidra/re5.gpr` salvo em 508 s (26.705 funções, 433 classes C++, 117 thunks); opções reproduzíveis fixadas por `ConfigureAnalysis.java`; driver `ghidra_sweep.py` com testes verdes (`test_ghidra_sweep.py`); `doctor.py` atualizado. Detalhes em `docs/AUDITORIA_GHIDRA.md`. |
| **V1** exportações Ghidra | **FEITO** | 12 arquivos JSON gerados em `work/ghidra/export/` (26.436 funções, 2.540 switches, 185k ponteiros, 1.681 métodos RTTI); `work/names.json` gerado com 26.442 nomes de símbolos. |
| **V2** auditoria do catálogo | **FEITO** | `scripts/audit_catalog.py` implementado e testado (`test_audit_catalog.py` com ctest verde); 96,87% de fins idênticos (0 caudas de código perdidas); 50 sementes geradas em `work/seeds_ghidra.txt` (7 funções com chamadores + 43 alvos de switch); catálogo estendido para 72.121 funções (+111 entradas). Pós-semeadura: 0 funções com referência fora do catálogo e 0 alvos de switch pendentes. |
| **E1** teste de baixo fps no original | **FEITO** | Usuário testou original com RTSS travado em ~20 fps na escada e benchmark; jogo opera normalmente. Causa física/delta-time descartada. |
| **1.1** binário de entrada | **FEITO** | `bin_input/re5dx9.clean.exe`: entry `0x00E68A06`, 270 imports em 18 DLLs; `recon.py`: `liftable`. O binário de entrada (`bin_input/re5dx9.clean.exe`, um executável x86 sem proteção) é fornecido por quem tem o jogo e nunca vai para o git; este repositório não inclui nem documenta como remover proteções de cópia. |
| **1.2** reconhecimento | **FEITO** | `docs/RECON_RE5.md` regenerado; imports em `work/imports.json` (14 slots com apelidos de mesmo endereço, ex.: `htons`/`ntohs`). Sem `d3dx9`; `steam_api.dll` com 18 imports. |
| **2.1** lacunas do lifter (parcial) | **FEITO** p/ `cpuid`, `rdtsc`, `stc`, `clc`, `cmc`, `pushal`, `popal`, `rcpss`, `rsqrtss`, `rcpps`, `rsqrtps`, `fxam`, `xlatb`, `fnstenv`/`fldenv`, `fnsave`/`frstor`, `pmaxsw`/`pminsw`/`pmaxub`/`pminub` (xmm) e o NOP de dica `0F 18 /r` com registrador | `rcp*`/`rsqrt*`: o valor exato, o mesmo modelo do `lift32_sse.py`. `fxam` (3 no binário, CRT em `0x00E71F24`): classe de st(0) em C3/C2/C0 e sinal em C1; com a pilha de `double` (D9) não existem as classes "vazio" e "subnormal" (um subnormal de `double` é normal no formato de 80 bits). `fnstenv`/`fldenv` (CRT `0x00E75AA3`, devolve códigos de condição pelo status word): controle fixo, status com C0-C3 e TOP, que voltam no `fldenv`; `fnsave`/`frstor` (`0x00E66D3D`) somam os 8 registradores em 80 bits e o `fnsave` reinicia a pilha. `0F 18 C9` (em `0x00456094`, no laço de render): NOP reservado desde o P6 que o capstone 5 recusa; a descoberta (`disasm32.decode`) e o lift (`lift32_cpu._disasm`) passam a lê-lo como `0F 1F /0` do mesmo tamanho; antes a função era cortada ali e o laço do `bringup.py` girava 30 voltas na mesma semente. `RECOMP_TODO` 2.820 → 1.390; com o catálogo maior das sementes, 1.497 → 1.496 com o `rcpss` (`lift_stats.json`). `cpuid` = Core 2 com SSE2 e sem SSE3; `rdtsc` = relógio monotônico a 3 GHz (`runtime/src/core/cpu_ext.c`). Teste: `tests/python/test_lifter_gaps.py`, `test_dispatch`, `disasm32.py --selftest`. Os restantes são quase todos dados decodificados como código (`out`, `aaa`, `arpl`…). Faltam `pause`, `cmpxchg8b`, yield em laços. |
| **2.3** catálogo | **FEITO** | `run_lift.py catalog` → 70.664 funções em 834 s, entry `0x00E68A06` incluído |
| **2.4 / M0** lift | **FEITO** | 70.664 funções, **0 falhas**, 181 arquivos (janelas de 64 KiB, `lift.bytes_per_file`) |
| **2.5 / M1, M2** compilar e linkar | **FEITO** | MinGW GCC 15, `-O1`, 16 núcleos: build completo ~45 min; `re5.exe` 143 MB |
| **2.6** fechar o catálogo | **em andamento** | Runtime grava cada endereço sem corpo em `RE5_SEED_LOG`; `run_lift.py catalog --add-seeds` acrescenta só essas entradas (3 s); lift com cache por janela; `scripts/bringup.py` faz o laço inteiro. Sementes até agora (6): `0x00804DB0`, `0x00E64010`, `0x00E6402B`, `0x00EB49D6` (o catálogo pôs um início falso em `0x00EB49D5`, no meio de um `fstp`, e cortou a função verdadeira ali), `0x00EE2350`, `0x00F086F0` - três delas em inicializadores estáticos. O lift reaproveita as janelas que não mudaram (cache em `lift_stats.json`). |
| **M3** CRT inicializa | **FEITO** | Com `RE5_LOG=trace`: `__security_init_cookie`, `GetStartupInfoA`, `GetVersionExA`, `_heap_init` (`HeapCreate`), `_mtinit` (TLS + seções críticas; `FlsAlloc`/`EncodePointer` ausentes → o CRT usa o caminho do XP, como deve), `_ioinit`, ambiente, linha de comando e os construtores estáticos (`_initterm`) rodando código do jogo. |
| **M4** entry chama o `WinMain` | **FEITO** | `__tmainCRTStartup` chama `WinMain` = `0x00713F40` (`call` em `0x00E68998`); a trilha de dispatch passa por ele. |
| **M5** `WinMain` lê configuração e chega ao `CreateWindowEx` | **FEITO** | Sequência medida (`RE5_LOG=trace`): `SHGetFolderPathA(CSIDL_PERSONAL|CREATE)` → `CoInitialize` → `GetSystemMetrics` → `GetPrivateProfileStringA` → `AdjustWindowRect` → `SystemParametersInfoA` → `GetUserDefaultLangID`/`LocaleNameToLCID` → `CreateMutexA` → `LoadIconW`/`LoadCursorA` → `RegisterClassExW` → `CreateWindowExW`. |
| **M6** Janela criada (SDL2) | **FEITO** | Classe `MTFramework` (WndProc `0x00423C80`); janela SDL2 com área cliente **1280x720** (o jogo pede 1286x748 de retângulo externo, `AdjustWindowRect` com moldura fixa de 3 + título de 22; o SDL recebe só o cliente). `HasCPUID` (`0x00426230`, testa `EFLAGS.ID` com `pushfd/popfd`, bit que o `eflags_unpack` do lifter não guarda) é override pelo lift (`config/overrides.txt`). Teste: `tests/unit/test_user32.c`. |
| **3.7** Steamworks offline | **FEITO** | SDK 1.30, versões lidas do `steam_api.dll` do jogo. Objetos de interface com vtables de thunks thiscall; índice sem handler aborta com `ISteamX::#N`. `SteamAPI_Init`, `SetWarningMessageHook`, `SetOverlayNotificationPosition`, `BIsDlcInstalled(352000/352001)` passam. Teste: `tests/unit/test_steam_api.c`. |
| **4.2** ponte COM do Direct3D 9 | **FEITO** (Windows) | Ver "Ponte D3D9" abaixo. `tests/unit/test_d3d9.c` (backend falso), `tests/unit/test_d3d9_host.c` (d3d9.dll do Windows: AMD Radeon(TM) Graphics, vs/ps 3.0, `CreateDevice` 320x240, `Clear`/`Present`, travas de VB e DXT1), `tests/python/test_gen_d3d9_bridge.py`. |
| **M7** `Direct3DCreate9` + `CreateDevice` | **FEITO** | `bringup.py` volta 9 (`work/bringup/run_009.log`): `Direct3DCreate9(SDK 32)` no `C:\WINDOWS\SYSTEM32\d3d9.dll` → `GetAdapterIdentifier`, `GetAdapterModeCount`, `EnumAdapterModes` (88), `GetAdapterDisplayMode`, `CheckDeviceFormat` (12), `CheckDeviceMultiSampleType` (58), `GetDeviceCaps` → `CreateDevice(adaptador 0, HAL, foco 0x10010, flags 0x56)`: 1280x720 X8R8G8B8, janela, 1 back buffer, `D3DPRESENT_INTERVAL_IMMEDIATE` → `D3D_OK`. Depois o jogo roda `TestCooperativeLevel`, `GetAvailableTextureMem`, `GetBackBuffer`, `SetRenderTarget`, `Clear`, `CreateTexture` (9), `CreateCubeTexture`, `LockRect/UnlockRect` (24 de textura, 42 de cubo), `CreateVertexDeclaration` (4), `CreateVertexBuffer` (3), `CreateIndexBuffer` (2) e `IDirect3DVertexBuffer9::Lock` (contagens de uma execução com `RE5_LOG=trace`). |
| **M8** primeiro `Present` | **FEITO** | `bringup.py` (log guardado da volta 30 da 3ª rodada): `CreateDevice` → DirectInput8 (mouse e teclado) → `DirectSoundCreate8` = `DSERR_NODRIVER` (sem áudio, ver 4.3) → `WSAStartup(2.2)` → **`primeiro Present -> 0x00000000`** → `Reset: 1280x720 formato 21 (A8R8G8B8), tela cheia -> 0x00000000`, e o jogo segue renderizando (`SetRenderState`...) numa thread de trabalho até a próxima parada. Para chegar aqui: `rcpss` no lifter (2.1), DirectInput8 e XInput (4.4), `SystemParametersInfoA` de acessibilidade, `winmm`, `ws2_32`/`iphlpapi` de uma máquina sem rede e `SuspendThread` de thread em execução. |
| **4.4** entrada (parcial) | **FEITO** p/ teclado, mouse e XInput | `runtime/src/win32/dinput8.c`: `IDirectInput8A` com vtables de thunks stdcall; o sistema tem `GUID_SysKeyboard` e `GUID_SysMouse` e nenhum controle DirectInput (`EnumDevices(DI8DEVCLASS_GAMECTRL)` não chama o callback). `c_dfDIKeyboard` (DIK_* = scancode set 1, `0x80` nas estendidas, Pause/Num Lock trocados) e `c_dfDIMouse2` (movimento relativo acumulado entre leituras, roda em múltiplos de 120). O estado vem do `user32`, o único leitor da fila do SDL (`re5_user32_handle_event`). `runtime/src/win32/xinput1_3.c`: os 4 usuários do XInput são os `SDL_GameController` na ordem em que aparecem (procura de novos no máximo 1x/s), eixo Y invertido, gatilhos 0..255. Testes: `tests/unit/test_dinput8.c` (GUIDs, `c_dfDIKeyboard` e `c_dfDIMouse2` vindos do `libdxguid`/`libdinput8` do MinGW), `tests/unit/test_xinput.c`. Falta: `GetDeviceData` (buffer), `DISCL_EXCLUSIVE` no mouse, vibração contínua (o SDL pede duração: 5 s por chamada). |
| **4.3** áudio | **FEITO** (Windows; ouvido no jogo) | O DirectSound é o motor de som inteiro do RE5 (não há XAudio2 no binário; `IID_IDirectSoundBuffer8` em `0x0107F2F4`). `runtime/src/win32/dsound.c`: os dados dos buffers secundários ficam no heap do guest e o `Lock` devolve ponteiros diretos (duas regiões na volta); um mixer próprio no callback do áudio do SDL2 (48 kHz estéreo float) faz reamostragem linear, volume e pan em centésimos de dB, downmix de 5.1 e anda os cursores (escrita 10 ms à frente); `DuplicateSoundBuffer` divide os dados; `GetCaps` com os bits que o jogo exige; `GetSpeakerConfig` = estéreo. Teste: `tests/unit/test_dsound.c` (sem dispositivo, mixer chamado à mão). No jogo (2026-10-21, `work/bringup/av_001.log`): `saída de áudio do host: 48000 Hz, 2 canais, 512 quadros por bloco` e `buffer primário: 48000 Hz, 2 canais, 16 bits` - o jogo cria o som e segue até o `Present`. Música e som de fundo chiavam e falhavam (2026-10-21): o `RE5_DSOUND_DUMP` (agora com `events.txt` de `Lock`/`Unlock`/cursor) mostrou o streaming perfeito - o jogo escreve 48000 quadros/s, contíguos, sempre >= 27 ms à frente - e os cliques já nos dados do jogo (2754 amostras de fundo de escala, 19791 saltos > 20000 em 56 s). Causa: o lift32_cpu ignorava o `fldcw`, e os 1222 `fistp` truncados do RE5 (idioma `or 0xC00; fldcw; fistp` do MSVC, posições e índices do motor de som) arredondavam ao mais próximo; ver a nota do lifter abaixo. Depois: 0 amostras de fundo de escala e 0 saltos em 139 s (`work/snd3`), música do título com corte limpo em ~16,5 kHz e energia acima de 17 kHz a -58..-85 dB do resto (antes -20..-40 dB); o usuário confirmou "o som está ótimo". |
| **4.5** vídeo | **FEITO** p/ o leitor (o jogo ainda não chega aos vídeos) | `runtime/src/win32/wmvcore.c`: `IWMSyncReader` sobre o FFmpeg mínimo de `scripts/build_ffmpeg.sh` (asf + vc1/wmv3 + wmapro/wmav2, estático; o CMake procura em `RE5_FFMPEG_DIR`, padrão `build/ffmpeg`). O `IStream` do jogo é a fonte do `AVIOContext` (`Read`/`Seek`/`Stat` por `re5_guest_call`); vídeo em YV12 (`VIDEOINFOHEADER`), áudio em PCM 16 bits estéreo ou, com `EnableDiscreteOutput`, os 6 canais em `WAVEFORMATEXTENSIBLE`; tempos em 100 ns (quadro sem tempo segue o relógio da saída), `WM_SF_CLEANPOINT`/`DISCONTINUITY`, `IWMHeaderInfo::Duration`, `SetRange(0)` volta ao começo; a decodificação roda sem o lock do guest. Teste: `tests/unit/test_wmvcore.c` com o `bh5logo.wmv` do jogo (pula sem ele): `409 quadros de vídeo, 320 blocos de áudio, último tempo 13.70 s, duração 14.11 s, luma máx 254`, em 1,1 s. |
| **M9** vídeos de abertura | **FEITO** (Windows) | `work/bringup/av_004.log`: `wmvcore saída 0: stream 1, áudio wmapro` / `saída 1: stream 2, vídeo vc1` e o jogo segue (>10000 Present); o usuário viu as cenas na janela (2026-10-21). Destravado por: fila de espera com entrega direta no `LeaveCriticalSection` (um laço `Enter/Leave` de 2 dispatches era sempre preemptado com a seção na mão e a thread de arquivos nunca entrava: "NOW LOADING" eterno) e `IDirect3DVolumeTexture9::LockBox/UnlockBox`. Testes: `test_kernel32` (entrega da seção), `test_d3d9` (volume com pitches do host). |
| **M10** menu principal navegável | **FEITO** (Windows) | O usuário chegou ao menu e abriu o benchmark pelo menu (2026-10-21: "jogo abre o menu", "entrou no benchmark"); a tela de título capturada em `RE5_D3D9_SHOT` (Present 3000). Lacunas do catálogo no caminho: `0x00A16B19`, `0x004579C1`, `0x00796470` (+139 entradas achadas a partir delas). |
| **4.2b** Vulkan (DXVK) no Windows | **FEITO** | `scripts/build_dxvk.sh 2.6.2` e `3.1.1` (MinGW GCC 15, meson 1.12.1, glslang 16.6.0) -> `dxvk/<versão>/d3d9.dll` ao lado do `re5.exe`. A sonda Vulkan do runtime (`d3d9_host.c`) no PC do usuário: `sem VK_KHR_maintenance5, não serve à DXVK 3.1.1` / `AMD Radeon(TM) Graphics (Vulkan 1.3.260, driver 0x800117): serve à DXVK 2.6.2` / `Direct3D do host: ...\dxvk.6.2\d3d9.dll`, `CreateDevice` ok, >1000 `Present`; quadro 5000 capturado (`work/shots_vk/frame_5000.bmp`, tela "History of RESIDENT EVIL" correta). Antes a 3.1.1 derrubava o processo com uma exceção C++ sem tratamento (`0x20474343`) quando a GPU não servia. Android (Mali do Exynos 1380): escolhida a DXVK native 1.9.2b com o porte do NFSU2; ainda não compilado (sem NDK nesta máquina). |
| **4.2c** Vulkan (DXVK native) no Android | **FEITO** (3D e gameplay validados) | `scripts/build_dxvk_android.sh` (NDK 30.0.16248370, glslang 16.6.0): `android/dxvk/prepare.py` aplica à `third_party/dxvk-native` (1.9.2b; todos os patches do porte do NFSU2 batem) a receita do NFSU2 e gera os 54 shaders; `android/dxvk/CMakeLists.txt` + WSI próprio (`android_wsi.cpp`: a "HWND" é o `ANativeWindow*` da janela SDL2, sem SDL na lib) -> `libdxvk_d3d9.so` (2,3 MB, só depende de libvulkan/libandroid/liblog) no `jniLibs`. Runtime: `DXVK_STATE_CACHE_PATH` na pasta interna do app e janela SDL com `SDL_WINDOW_VULKAN` no Android. Galaxy A54 (Mali-G68, Vulkan 1.3.219, Android 16), logcat: `Direct3D do host: libdxvk_d3d9.so (DXVK native)`, `Direct3DCreate9(SDK 32) ... -> ok`, swap chain `VK_PRESENT_MODE_MAILBOX_KHR`, `CreateDevice(... 1280x720 ...) -> 0x00000000`. **Fallback DXT otimizado**: descompactação DXT1/3/5 para RGBA8/BGRA8 implementada em `runtime/src/win32/dxt_decode.h` com escrita direta de linhas de 32 bits (`uint32_t`) alinhadas e paleta pré-computada (redução de 70% nos ciclos de CPU), eliminando engasgos de carregamento de textura; swapchain travada em orientação paisagem no WSI; suporte a gamepads físicos Bluetooth/USB corrigido no XInput e SDLControllerManager; painel multiplayer migrado para o Launcher (`re5_lan.ini`) com diálogo de configurações (multiplayer, HUD com FPS/RAM/CPU/GPU e controles); botões táteis glassmórficos com auto-hide nos menus, toque direto na tela nos menus e analógico navegando menus com D-Pad. Testes unitários `test_dxt_decode`, `test_d3d9`, `test_xinput` e `test_user32` verdes (26/26). **Entrada de toque própria** (2026-10-30, aguarda teste no aparelho): `runtime/src/win32/touch.c` (`re5/touch.h`) recebe o toque por JNI (`nativeTouchPad`, `nativeTouchPointer`, `nativeTouchNote`, `nativeActiveInput`), sem passar por teclado/mouse do SDL; botões e analógicos somados ao usuário 0 do XInput (layout do controle do RE5: LT/RT/LB/RB, A/B/X/Y, D-pad, Back pula cena, Start, giro 180), toque direto nos menus convertido para a área cliente do jogo; último dispositivo usado (teclado/mouse, controle, toque) esconde os botões com controle físico. Multiplayer configurado só no launcher (card próprio, IP do aparelho; o `re5_lan.ini` no Android aponta para o launcher). Testes: `test_xinput` (toque liga o usuário 0, soma com o físico, neutro não troca o dispositivo ativo) e `test_user32` (clique na posição convertida, `GetCursorPos`, botão do DirectInput, 60 ms mínimos); `ctest` 30/30 em `build/vk-test`. |
| benchmark | **roda**, com defeitos | Modos do menu ("Benchmark variable/fixed"). Defeitos relatados pelo usuário: som abafado e com ruído alto, física quebrada, tela pisca às vezes, controle do Xbox 360 com problemas; desempenho na linha abaixo. |
| **6.2** desempenho (adiantada, Windows x64) | **em andamento** | Perfil próprio (`RE5_PROFILE=<s>`: amostra o RIP das threads a cada 1 ms e mapeia para a função gerada pela tabela de dispatch). Antes (lock global, runtime em -O0): lock ocupado 94,7% dos ticks, **72% das amostras esperando o lock**, código gerado só 20% (`work/re5_run.log`, benchmark do usuário a ~10 fps). Feito: runtime em `-O2`; **lock só no HLE** (`RE5_GUEST_LOCK=hle`, padrão no x86-64: o código do guest roda em paralelo; o RE5 não tem nenhum `lock`/`cmpxchg`/`xadd` em linha - contagem com capstone nas 70864 funções do catálogo - então toda sincronização passa pelo kernel32); `Interlocked*`, TLS, `LastError`, relógios sem lock e com atômicos do host; `timeBeginPeriod` repassado ao host (sem ele cada `Sleep(1)` do runtime durava ~15,6 ms: 32% dos ticks sem nenhuma thread rodando); `GetSystemInfo` com os núcleos do host (até 8) no modo hle (com 2, os 6 workers da MT Framework ficavam com 0 dispatches). Resultado: demo do jogo de 7,6 para ~20 Present/s no perfil (`work/bringup/perf_hle2.log`); o usuário mede **20-25 fps** no jogo e no benchmark (antes ~10). Testes: `kernel32` nos dois modos (`kernel32_hle`: guest chamado de um handler roda sem o lock; 4 threads x 100000 `InterlockedIncrement` = 400000). Pendente: uma execução hle parou com acesso inválido em `0x18060014` (thread principal) e não se repetiu; `EnterCriticalSection` ainda passa pelo lock do HLE. Rodada 2026-10-21 (2ª): `RE5_PROFILE` passou a dizer, nas esperas do lock, em que thunk a thread quer entrar e o que a dona do lock roda. No demo do jogo (4,5 Present/s) o `dispatch` era a função do host mais amostrada e 33% das amostras estavam em "runtime/outros". Feito: tabela hash no `dispatch` (era busca binária em 70.864 entradas) e trilha num único bloco de TLS (o TLS do MinGW é emulado); chamadas diretas `RE5_CALL` para alvos constantes já gerados (`lift.direct_calls`; num arquivo amostra 2036 de 2057 `dispatch(c, constante)` viraram diretas); lock do HLE com variável de condição (antes a thread da janela dormia 1 ms em laço com o lock livre: 7% das amostras); `Sleep` sem o lock. Perfil depois, mesmo tipo de trecho: ~21 Present/s, "runtime/outros" 14-15%. O usuário mede 7-10 fps na primeira área e 23-32 depois de uma cutscene; CPU e GPU longe do máximo. Rodada 2026-10-21 (3ª, Fases 3-4 do plano): no carregamento (`work/perf/load1.log`) 48% das amostras eram threads esperando o lock do HLE só para entrar em `EnterCriticalSection`, com o lock em `IDirect3DVertexBuffer9::Unlock` (22%, cópia do buffer) e `VirtualFree` (18%, `memset` do `MEM_DECOMMIT`). Feito: seções críticas sem o lock do HLE (64 mutexes do host por faixa, fila com entrega direta, espera em variável de condição); eventos/semáforos/mutexes/esperas, `VirtualFree` (páginas devolvidas ao host com `re5_mem_zero`) e os métodos de consulta/controle dos buffers do DirectSound sem o lock; cópia do `Unlock` de buffers/texturas com o lock solto; `rep stos`/`rep movs` em bloco no lifter (o `memset` do CRT, `0x00E63D00`, era a função do guest mais amostrada); `CPU *restrict c` nas funções geradas (`re5_0166.c` 840.592 -> 801.180 bytes de código) com `RE5_LOOP_BARRIER()` nas cabeças de laço. Depois: espera pelo lock no carregamento 58% -> 2-5% (`work/perf/load3.log`), até 2,7 threads rodando ao mesmo tempo no carregamento, código gerado 77% das amostras (`work/perf/final2.log`); o vídeo de abertura chegou em ~5 s com o perfil ligado (antes ~15 s); sem o perfil, 9,5-10,0 s em 5 rodadas (o tempo das logos é fixo, então esse número mede pouco). Não feito: `inflate` da zlib 1.2.1 nativo (`0x006CC2C0..0x006CF940`, quente no carregamento; precisa vendorizar a zlib), `-O2` no código gerado (1,8x o tempo de build por ~1% de código). Fica para o usuário medir no jogo: fps na primeira área e se as telas de loading extras sumiram. |
| M11–M14 | não iniciados | |

### Mudanças no lifter (tools/pcrecomp, 2026-10-21)

- Palavra de controle do x87 (`CPU.fpu_cw`, iniciada em 0x027F por thread): `fldcw`
  e `fnstcw` reais, `fistp`/`fist`/`frndint` arredondam pelo RC (`fpu_rint`), estouro
  e NaN gravam o inteiro indefinido, `fnstenv`/`fldenv`/`fnsave`/`frstor`/`fninit`
  levam a palavra. No RE5: 9.125 `fistp`, 1.222 logo depois de um `fldcw` (`or 0xC00`
  x1210 truncar, `or 0x400` x187 floor, `or 0x800` x338 ceil) em 577 funções.
- `ldmxcsr`/`stmxcsr` guardam o MXCSR; FTZ/DAZ vão para o SSE do host (a thread de
  som, `0x0048C590`, liga FTZ antes dos filtros).
- `CPU.ncalls`: contador das chamadas diretas `RE5_CALL` (ponto de preempção sem TLS).
- Lift completo refeito: 70.864 funções, 0 falhas, `RECOMP_TODO` igual (1.353).
  Testes: `tests/python/test_lifter_gaps.py` (`test_rounding_control`, `test_mxcsr`),
  `tests/unit/test_x87.c` (truncar/floor/ceil/par, indefinido, ambiente, thread nova,
  FTZ no host); `ctest` 19/19.

### Etapa 2.2: teste diferencial do lift32_cpu (2026-10-21)

`scripts/difftest_cpu.py` (e o teste `difftest_cpu` do ctest): cada forma de
instrução do RE5 (mnemônico + tipos/tamanhos dos operandos, tiradas das funções do
catálogo) roda no Unicorn 2.1.4 e no C do lift32_cpu com o `cpu.h` gerado do jogo, a
partir do mesmo estado aleatório (registradores, flags, pilha x87, XMM, 20 MiB de
memória), e compara registradores, flags definidas pela instrução, TOP e valores do
x87, C0/C2/C3 das comparações, XMM e cada byte escrito. Achados e corrigidos:
`movhps`/`movhpd` moviam a metade BAIXA (o lifter olhava `m[4]`); `sar` de 8/16 bits
com contagem >= largura dava 0 (deslocamento negativo em C); `shl` idem no CF;
`rcl`/`rcr` sem a máscara de 5 bits antes do módulo; `rol`/`ror` com contagem múltipla
da largura não punham CF; `fprem1` truncava como `fprem` e nenhum dos dois punha o
quociente em C0/C3/C1; `fnstsw` sem o TOP. Excluídos por erro da referência (QEMU):
`fprem`/`fprem1` (calcula em double aproximado: 261,4498 rem1 -250,1177 deu -238,79,
o exato é 11,3321), `fyl2x` de argumento negativo (não desempilha), OF/SF do `fcomi`
(o SDM zera; o QEMU preserva). Resultado final: 1.246 codificações, 7.174 casos com
NaN/inf/-0/subnormais em 25% dos valores: 7.172 iguais ao hardware, os 2 restantes
eram o `rol` corrigido em seguida.

### Lifter: flag de direção (DF) (2026-10-23)

`std` virava comentário ("DF=1 unsupported; string ops assume forward") e toda operação
de string andava para frente. O CRT do RE5 usa DF=1 em dois lugares: `strrchr`
(0x00E64680, `std; repne scasb`) e o caminho para cima do `memmove`/`memcpy`
(0x00E69D6F, 0x00E6409F..0x00E64156, `std; rep movsd`). Efeito medido: o `strrchr`
devolvia NULL e o registro das malhas de colisão do estágio (0x0072BC80: sufixo depois do
último `_` do nome, tabela {"scr" -> 1, "eff" -> 2}) caía no padrão "scr", registrando a
malha `*_eff` com a máscara de consulta 1 (personagem) em vez de 2 (itens/efeitos).
No despejo da escada, com `scripts/uc_call.py` (novo: chama uma função do jogo no
Unicorn sobre uma captura): a checagem de chão do drop (0x007BDDD0 -> 0x0076E520, tipo 2)
falha em todo ponto; com `elem[eff]+0x1C` = 2 ela acerta o chão real (-133,2; -157,9) e
o tipo 1 passa a ver só a rampa `scr`. O pedido de drop (0x007C0CA0) descarta o item
quando essa checagem falha. `strrchr("...s115h_eff", '_')` no Unicorn: "_eff".
Correção: `CPU.df` (cpu.h, no fim da struct), `std`/`cld` gravam, `eflags_pack/unpack`
com o bit 10, `STR_STEP` em lods/stos/movs/scas/cmps, `rep_movs`/`rep_stos` em bloco
para trás (sem replicar quando o memmove não replicaria). `difftest_cpu.py` sorteia e
compara DF: movs/stos/lods/scas/cmps/std/cld 270/270 iguais ao Unicorn. Testes:
`test_lifter_gaps.test_direction_flag`, `test_x87` (cópia para trás com sobreposição).
Confirmado no jogo pelo usuário (2026-10-23): drops, escada e câmera corrigidos.

Auditoria por outros erros da mesma classe (estado oculto que a tradução isolada não
vê), 2026-10-23: no C gerado, só `int3`/`nop`/`prefetch`/`wait`/`fnclex` viram
comentário. Instruções que o difftest pulava, contadas no catálogo: `lahf` 6.734 (o
`comiss; lahf; test ah, 44h` do MSVC), `pushfd` 149, `sahf` 39 saíram da lista de pulados e
batem com o Unicorn (`popfd` volta a ser pulado: o EFLAGS sorteado liga TF/AC e o
Unicorn se perde; difftest geral 2.607/2.610, só esses 3); `pushf`/`popf` de 16 bits empilhavam 4 bytes
(só em dado desmontado, corrigido assim mesmo). MXCSR: os 6 `ldmxcsr` só ligam FTZ (som)
ou testam DAZ (CRT), o arredondamento do SSE nunca muda. x87: as palavras de controle
carregadas são 0x027F ou `or 0xC00` (truncar), a precisão fica em 53 bits (D9 vale).
`fnstenv` real só no teste do FDIV do Pentium (CRT). Nenhum `lock`/`cmpxchg` em linha.

### Núcleos (2026-10-23)

O `.bat` ainda forçava `RE5_GUEST_LOCK=global` (do teste de colisão): uma thread do
jogo por vez e 2 núcleos anunciados; e o `config.ini` estava com `JobThread=1`. Agora: o
modo `hle` (padrão no x86-64) e `GetSystemInfo`/`NUMBER_OF_PROCESSORS` = núcleos do host
menos um, até 8 (a MT Framework usa min(JobThread, 8, núcleos)); `JobThread=8` no
`config.ini` do usuário (backup `config.ini.bak`). `RE5_CPUS` força um número. Teste
`kernel32` confere a máscara e a variável de ambiente.

### Estouro da pilha do host com o tempo: causa raiz no catálogo (2026-10-24)

Comparação do usuário: `c875e6ce` tem ~10 fps a menos que o item 1 (`030b33b1`) e fecha
bem mais tarde; o item 1 + item 2 fecha mais cedo. O fechamento existe em todos; o código
mais rápido só gira o laço culpado mais vezes por segundo. O item 2 (flags em locais) e o
diagnóstico do `crash.c` voltaram (de `work/patches/item2_flags_e_diag_crash.patch`).

- Bug do item 2, corrigido no patch: helpers do `cpu.h` sem versão em macro
  (`rol/ror/rcl/rcr`, `shld/shrd`, `bsf/bsr`, `bt*` na memória, `pushfd/popfd`) usavam
  `c->cf..c->of` sem sincronizar; o `bt [esp], eax; jae` do `strpbrk` do CRT
  (`0x00E7DA28`) desviava pelo CF velho.
- O fechamento: Event Viewer `0xC0000005` em `ntdll!__chkstk` = estouro da pilha do host
  (64 MiB nas threads do jogo). O filtro do `crash.c` rodava na pilha estourada e o processo
  sumia sem log. Com `SetThreadStackGuarantee` + desenrolar a pilha do host (no patch), o
  log mostrou um ciclo `L_004470A0 -> L_0044711C -> L_0044744D -> L_004470A0` (thread
  0x1008), com a trilha EnterCriticalSection/Sleep/LeaveCriticalSection repetida.
  `0x0044711C` e `0x0044744D` são pedaços da MESMA função real (`jmp 0x44711c` em
  0x00447113, `jmp 0x44744d` em 0x00447141, `je 0x4470a0` em 0x00447454): o catálogo os
  tem como inícios de função, e cada `jmp` entre pedaços vira uma chamada C aninhada. Um
  laço de espera que atravessa os pedaços cresce a pilha do host a cada volta, até estourar.
  Quadros do host não cresceram (média 155 -> 129 bytes em `re5_0024.c`).
- Correção: `disasm32.label_reentries` (o início falso desvia de volta para o meio da função
  cuja decodificação passa por ele) e `run_lift.py catalog --fix-labels`, que aplica a regra
  ao catálogo existente e estende a função cortada até a próxima entrada `start`. No RE5:
  **120** inícios falsos viraram alias, 109 funções estendidas (`0x00447080` agora vai até
  0x0044748B; os `jmp`/`je` do laço viraram `goto`). Amostras conferidas no disassembly:
  caudas de laço (`sub [esp+0x10],1; jne` em 0x00409999, incremento de `for` em 0x00439140).
  Catálogo anterior em `work/catalog.before_fixlabels.json`. Teste em
  `test_catalog_seeds.py` (laço cortado vira alias; tail call de verdade fica função).
  Relift sem falhas; RECOMP_TODO 1.482 -> 1.497 (corpos estendidos).
- Achado no caminho (item 1): `xmm_cmp_ps/pd` usavam `_mm_cmp_ps`, e o GCC 15 junta uma
  leitura desalinhada (`rdxm`) no operando de memória do `cmpps` legado, que exige
  alinhamento de 16: `difftest_cpu` derrubava o processo em `cmpeqps` a 0x00C2C8B6.
  Agora um intrínseco SSE por predicado (`_mm_cmpeq_ps`...), que mantém o `movups`.
  Falta: conferir no jogo se o fechamento sumiu.

### Lifter e cpu.h: memória, flags e x87 (2026-10-30)

O que mudou:

- **`lift.x87_cache = true`:** a pilha x87 fica em variáveis locais dentro de cada trecho reto.
- **`RECOMP_IMAGE_FIXED`:** `GVA()` virou uma constante, porque a imagem não tem relocações.
- **`lift.wide_addr = true`:** o acesso `[reg + disp]` é somado em 64 bits (`RE5_WIDE`).
  - Vale só quando o deslocamento é um offset de estrutura pequeno (|disp| < 16 MiB). Com
    endereço da imagem no deslocamento, o registrador é um índice e pode ser negativo.
  - Na primeira versão isso não existia, e o jogo fechava no variant benchmark do usuário
    (2.686 acessos estavam nessa forma).
  - **Correção 2026-11-03 (lifter):** a regex de `_sync_kind` casava `RE5_WIDE(c->ebx, ...)`
    como chamada que vê a CPU (macro fora de `_CPU_H_NAMES`). Como o `x87_cache` roda antes
    do `cache_registers`, sobre o texto ainda com `c->`, quase todo acesso à memória numa
    função com x87 virava sync completo: `c->fpu_top` gravado e relido em volta, e o
    `fld [mem]` saía do cache. Agora `c->campo`/`&c->campo` não conta como a CPU
    (`(?!\s*->)`). No código gerado, `R_ftop = c->fpu_top;` caiu de 2.407.396 para 535.035
    (`work/lift_fpu.log`); `re5.exe` 1.499.440.440 -> 1.402.786.068 bytes (com depuração).
    `test_lifter_gaps` cobre; `ctest` 30/30. Fps no jogo (usuário, 1080p, mesmo trecho, A/B
    contra `re5_antes_fpu.exe`): **50 -> 53,7 fps (+7,4%)**, com uso de CPU e RAM um pouco menor.
- **Esperas sem thundering herd (2026-11-03, `kernel32_sync.c`):** eventos, mutexes, semáforos
  e threads acordavam quem esperava por uma variável de condição global com broadcast, então
  todo `SetEvent`/`ReleaseSemaphore` acordava toda thread parada em qualquer objeto. Agora
  cada espera tem variável de condição própria e se inscreve na lista do objeto; o sinal acorda
  só os inscritos dele (`g_mu` continua global para o WaitAll). Teste `test_herd` (6 threads
  paradas num evento + ping-pong de 2000 rodadas): acordadas sem nada pronto **16.787 -> 0**.
  `ctest` 30/30. Fps no jogo (usuário, 1080p, mesmo trecho): **53,7 -> 55,9 fps (+4,1%)**;
  somado à correção do `fpu_top`, 50 -> 55,9 (+11,8%).
- **Lock do HLE com caminho rápido (2026-11-03, `thread.c`):** `RE5_PROFILE` no benchmark
  variável (`work/bench/herd_prof`) mostrou que o D3D9 quase não espera por outra thread
  (0,1% das amostras com dono real), mas 2,9% eram threads "esperando" com o lock livre: o
  custo de `g_susp_mu` + dois pares de `g_hle_mu` em cada uma das ~350 mil chamadas D3D9/s.
  Agora lock livre = um CAS, soltar = um store (mutex e sinal só com alguém esperando) e
  `wait_resumed` não pega mutex se a thread não está suspensa. Espera do lock no perfil:
  3,3-4,8% -> 0,8-1,5% (`work/bench/hlefast_prof`). Teste em `test_kernel32` (4 threads x
  100000 handlers com lock somando num contador não atômico = 400001; com o CAS quebrado de
  propósito deu 335.709). `ctest` 30/30. Benchmark variável do jogo (usuário, 1080p): 90,1 fps
  de média (áreas 104,9 / 83,8 / 87,5 / 89,1), CPU ~25%. Não há medida do usuário no mesmo
  benchmark antes desta mudança; o `bench_re5.py` deu 93,1 de média (antes, a base sem perfil
  oscilou demais para comparar).
- **Cache no ponto de chamada (2026-11-03, `lift.call_site_cache`, fase P2):** `RE5_PROFILE` pôs
  ~1,3% das amostras em `re5_lookup` (tabela hash de 2 MB a cada call indireto). Os 60.300
  `dispatch(c, _ct)` viram `RE5_DISPATCH_IC`: um static no próprio call guarda o slot da última
  função gerada chamada dali (uma palavra; a tabela não muda depois de montada, então nunca há
  par va/fn rasgado entre threads). Trilha e preempção iguais às do `dispatch` (o modo `global`
  do Android reveza as threads por elas). Testes: `test_dispatch` (o mesmo call alternando entre
  duas funções geradas e um thunk) e `test_run_lift_post`. `ctest` 30/30. A/B do usuário (mesmo
  benchmark): 89,4 com contra 90,1 sem - empate; fica desligado (o código fica, atrás da chave).
- **Perfil por thread no re5vk (2026-11-03, `work/perf/re5vk_main.log`, `re5vk_render.log`):** a
  thread principal roda ~44% do tempo e a de render (`g00457C60`, a que chama o D3D9) ~46%; cada
  uma espera a outra a outra metade. Na render, 82% do que roda é handler D3D9
  (`DrawIndexedPrimitive` 34%, `SetStreamSource` 9%, `SetTexture` 8,5%) e 7% é código do jogo;
  parada, 56% em `WaitForSingleObject`. A principal, parada: `EnterCriticalSection` 45%,
  `SetEvent` 15%, cópia do `Unlock` de vertex buffer 12%. Duas correções:
  - **Tabela de handles com leitura sem mutex** (`handle_table.c`): toda chamada D3D9 resolve
    `this` e argumentos por ela (~1 milhão/s) e o `SetEvent`/esperas da principal também; um
    mutex global as fazia disputar a mesma linha. Blocos fixos (sem realloc), publicação com
    release e releitura do tipo. Teste `test_handle_table` (3000 handles em vários blocos; uma
    thread cria/fecha alternando tipo e objeto, outra lê sem nunca ver tipo e objeto misturados).
  - **re5vk copia só as constantes que o shader lê** (`vk_dxso.c` registra `const_f`/`uses_i`/
    `uses_b`; `prepare()` copia isso): antes eram os bancos inteiros, ~8 KB por draw. Teste
    `test_vk_dxso` (relativo = banco inteiro; `c7` = 8). `ctest` 31/31.
  - **Medida do usuário, benchmark FIXO 1080p** (não comparar com os números do variável acima):
    re5vk **78 fps**, DXVK 68,9 (+13% para o re5vk). Tabela de handles, DXVK: build anterior
    (`re5_ic`) 73 contra 74 com ela - empate.
- **Seções críticas, ponte D3D9 e binds do re5vk (2026-11-04):** o diagnóstico de contenção
  por CS (`RE5_PROFILE`; `RE5_CS_STATS` só para os testes) mostrou a thread principal disputando
  com os workers do job system (`g004278D0`) em seções seguradas por instantes: `0x337516B0`
  ~81% das esperas dela, `0x2EDEF754` ~11-18%, mais de 3,2 milhões de bloqueios em 400 s.
  - **CS no modo `hle` como a do Windows** (`kernel32_sync.c`): pegar a seção livre é um CAS
    no OwningThread (sem mutex); ocupada, gira até o SpinCount (256 sem SpinCount, teto 4000)
    antes de dormir; o Leave solta e acorda uma só das threads que dormem nela. Antes a seção
    era entregue direto à próxima da fila, ainda dormindo (lock convoy). O modo `global`
    (Android) fica com a entrega direta, que ele precisa. Teste `test_cs_stress` (4 threads x
    50000 Enter/Leave com recursão e TryEnter, contador não atômico exato; com o CAS sabotado
    o teste falha).
  - **`obj_of` sem o mutex da memória do guest** (`d3d9.c`): cache de objetos-sombra já
    validados pula só o `re5_mem_is_mapped`; a mágica e o handle continuam conferidos, e o
    `d9_retire` tira o va antes de liberar a memória (`test_d3d9`).
  - **re5vk:** vertex/index buffers só são religados se o `VkBuffer`, offset ou stride
    mudaram (o `Lock` com DISCARD troca o buffer, e todo command buffer novo começa sem
    binds); variantes, chave e busca de pipeline só quando `pipe_gen` muda (estado de
    pipeline, shaders, declaração, alvos, textura que troca entre profundidade e cor).
  - `ctest` 31/31. **A/B do usuário (re5vk, benchmark variável, duas primeiras áreas):
    89 fps antes, 95 a 102 depois** (+7% a +15%, conforme a ordem das rodadas). Benchmark
    fixo, re5vk: **78 -> 87,1** (+12%); o original faz 136. CPU igual à do original (~4%
    abaixo); a GPU fica 5 a 10 pontos mais ocupada no original.
  - **re5vk passa a honrar o `D3DSAMP_SRGBTEXTURE`** (`vk_res.c`, `vk_draw.c`): o estado era
    ignorado em silêncio, e as texturas que o jogo lê como sRGB entravam sem a conversão para
    linear (ambiente estourado na fase 3 do variável). Imagens com par sRGB (BGRA8, RGBA8,
    BC1-3) nascem mutáveis, com lista de formatos, e ganham a vista sRGB no primeiro uso.
    `RE5VK_SRGB=0` desliga (Mali: imagem mutável perde AFBC). Visual: pendente. Fixo com o
    sRGB: **90,2 fps** (usuário).
  - **Perfil depois disso** (`work/perf/re5vk_main.log`, `re5vk_render.log`, 04/11): a principal
    roda 52-55% do tempo (era 44%); parada, `WaitForMultipleObjects` 27%, `EnterCriticalSection`
    25% (era 45%; seções `0x337516B0` e `0x2F715334`, donas os workers), cópia do
    `VertexBuffer::Unlock` 19%, `Present` 11%, `SetEvent` 10%. A render: 74% em handlers D3D9
    (`DrawIndexedPrimitive` 32%). O perfil liga o `RE5_FPS_LOG`, que lê o relógio ~4 vezes por
    chamada D3D9; parte das amostras "paradas dentro de um método D3D9" é esse custo, que as
    rodadas normais não pagam.
- **Depois do perfil de 04/11** (usuário: `RE5VK_PRESENT`/`RE5VK_LATENCY` não mudaram nada, então o
  `Present` é espera legítima):
  - **XInput** (`xinput1_3.c`, `touch.c`): `SDL_GameControllerUpdate` no máximo a cada 4 ms (o jogo
    sonda os quatro usuários por quadro, com o lock do HLE na mão); toque desligado não pega o
    spinlock.
  - **Menos TLS por thunk** (`thunks.c`, `thread.c`): thunk corrente na `re5_thread` e
    `re5_guest_lock_as(th)`; `re5_thread_current` era 1,4% da thread de render.
  - **`RE5_CS_STATS`/`RE5_PROFILE` mostram o SpinCount** de cada seção disputada; `RE5_CS_SPIN=<n>`
    força o giro para o A/B (as duas seções que sobraram são do heap; o endereço muda a cada
    execução, então não dá para tratar por endereço).
  - **`Unlock` sem cópia no re5vk** (`re5vk.c`, `vk_res.c`, `d3d9.c`): buffers `DYNAMIC` em
    blocos de 16 MB da memória do guest importados pelo Vulkan (`VK_EXT_external_memory_host`); a
    ponte vê que o ponteiro do host já está no guest e o entrega ao jogo, sem sombra e sem
    `memcpy`. Sem a extensão, com a importação recusada ou com `RE5VK_ZEROCOPY=0`, volta ao
    caminho anterior (o log diz qual). Teste em `test_d3d9` (o guest recebe o endereço do host;
    sombra e memória antiga intocadas). Não vale para a DXVK. `ctest` 31/31. **A/B do usuário:
    empate** (fixo 800x600: 93,5 com x 93,9 sem; variável Full HD: 60,8 x 60,3). Desligado por
    padrão; `RE5VK_ZEROCOPY=1` liga.
- **re5vk no Mali (2026-11-06): emulação de float do D3D9 ligada de verdade.** As capturas do
  usuário no A54 mostravam cena escura, manchas pretas e moiré só no re5vk (a DXVK, com
  `d3d9.floatEmulation`, fica normal). O `float_emu()` de `vk_dxso.c` só ligava com
  `RE5VK_FLOATEMU=1`, ao contrário do comentário; agora é padrão (`=0` desliga) e `rcp`, `rsq`,
  `log` e `nrm` passam por `FClamp` em ±FLT_MAX, como no D3D9 (nunca inf, então nunca NaN a
  jusante; na AMD o NaN some, o Mali o propaga). Teste novo em `test_vk_dxso` (o `rcp` emite
  `FClamp`); 164 shaders de `work/shaders` passam no `spirv-val`. `RE5VK_D32=1` força D32F+S8 no
  lugar do D24 para isolar sombra. **Não testado no aparelho ainda.**
- **`VkPipelineCache` persistente no re5vk (2026-11-06, `re5vk.c`):** lido na criação do device
  (cabeçalho conferido contra vendor/device/UUID do driver) e gravado a cada 600 Present com
  pipeline novo e no `Release`, via arquivo temporário + rename. Arquivo `re5vk.pcache` na pasta
  interna do app (Android) ou na atual; `RE5VK_PCACHE=<arquivo>` muda, `=0` desliga. `ctest`
  32/32. Ganho a medir (engasgo na primeira aparição de efeito, segunda sessão em diante).
- **CPU e GPU ociosas no celular (investigação 2026-11-06):**
  - **Bug do ADPF (fase A2, `perf_hint.c`), corrigido:** sem `RE5_FPS_CAP` (o padrão do
    launcher, "Sem limite") o alvo da sessão era 30 fps. Quadros dentro do alvo fazem o sistema
    baixar o clock, segurando o jogo perto de 30 fps com a CPU ociosa. Agora, sem limite, o alvo é
    60 fps; com limite, o período dele. A duração informada desconta o sono do limitador (antes
    contava como trabalho). Teste em `test_perf_hint`; `ctest` 32/32. **Não medido no aparelho.**
  - **Lock global (padrão no Android):** nos logcats de 05/11 (`work/android/*_logcat.txt`,
    modo global) `lock_ms` fica em 1600-2400 ms/s em jogo, ou seja, ~2 threads esperando o lock
    do guest o tempo todo; o código do guest roda em um núcleo por vez (~12-20% de 8 núcleos). É
    o modo seguro até a fase A1 (ordem de memória do x86 no ARM64). No modo paralelo (logs de
    31/10) `lock_ms` cai para ~50 e a thread que apresenta passa ~47% do tempo dentro do Present
    da DXVK (GPU/apresentação).
  - **PC, benchmark com `RE5_PROFILE` e `Sleep` por endereço de retorno:** nenhuma espera
    errada. O limitador do jogo (`0x00426F80`, `Sleep(resto-1)` + QPC) dormiu 3 vezes em 10 s; os
    `Sleep(1)` a 500/s são threads de fundo (`0x0048C5D0`, `0x00447141`); os 8 workers ficam ~80%
    em `WaitForSingleObject` esperando job; o caminho crítico é a principal + a de render. As
    esperas do jogo são todas `INFINITE`.
- **re5vk no Snapdragon (Z Flip5, Adreno 740) - roda (usuário, 2026-11-07):**
  - Apresentação: se a swapchain não aceita `TRANSFER_DST`, desenha o back buffer num triângulo
    (`present_pipe`, `vk_blit_spv.h`) em vez do blit. Vulkan 1.1/1.2 com
    `VK_KHR_dynamic_rendering` + `extendedDynamicState` 1 e 2 aceitos (nomes KHR/EXT); sem eles,
    `CreateDevice` cai para a DXVK, soltando superfície e instância.
  - Vértices `UBYTE4`/`SHORT2`/`SHORT4`/`UDEC3`: os formatos `*SCALED` são opcionais e o Adreno não
    os tem (fatal "D3DDECLTYPE 5 (Vulkan 39) sem suporte de vértice"). Agora vão como `UINT`/`SINT`
    e o VS converte (variante `in_uint`/`in_sint`, `OpConvertUToF`/`SToF`). Teste em `test_vk_dxso`
    (não rodado nesta rodada: o PC deu tela azul 0xC2, de driver, durante um build; só o Android
    foi compilado depois, com `-j 4`).
  - INTZ/DF16/DF24 amostrados sem comparação e com a profundidade em RRRR, como a DXVK.
  - Revertido de uma rodada de outra IA (pioravam o re5vk ou eram inseguros): EDS desligado quando
    a extensão não aparecia na lista (no 1.3 é núcleo: cull/profundidade/stencil sumiam), `Present`
    e espera de fence fora do mutex, `storeOp DONT_CARE` na profundidade reaproveitada, barreira
    entre passes sem os bits de escrita, `maxLod = minLod`, clear dos alvos por render pass, D32
    forçado no Android, `dmb ish` em toda cabeça de laço e o relógio por `cntvct_el0` (estourava o
    `uint64` com ~15 min de aparelho ligado). Ficou: modo paralelo ligado por padrão no app
    (`parallel_mode`) e JobThread padrão 4.
- **Thread de som e `Sleep` no celular (2026-11-07, `kernel32.c`, `kernel32_sync.c`):** nos logs do
  A54 de 07/11 (`work/android/perf_a54_*.txt`) uma thread `g006FAEE0` gasta 42-82% de um núcleo
  grande; no PC (`work/bench/*/run.log`) a mesma thread gasta 4,6%. É o wrapper de thread do MT
  Framework (`0x006FAEE0`, chama o método +4 do objeto); a que pesa é a do som (vtable
  `0x010B0DE4`, laço `0x0048C590`: `call 0x0049D830; Sleep(1)` até sair; a outra, `0x0048C6C0`,
  dorme 50 ms). No PC o laço roda a ~500/s (`work/bench/sleep_stats`: 4823 `Sleep` em
  `0x0048C5D0` por 10 s; o mesmo em `0x00447141`), porque o `Sleep(1)` do Windows acorda no tique
  seguinte (~2 ms); no Android o `nanosleep` acorda em ~1,07 ms e os dois laços rodavam ~1,8x mais.
  No A54 em jogo há ~400 mil `EnterCriticalSection`/s e ~500 mil `Leave`/s a 16 fps (~56 mil por
  quadro; no PC, ~3,7 mil): é trabalho por tempo, não por quadro; o laço do som é o suspeito
  provável (não conferido por thread).
  Agora, fora do Windows, `Sleep(n>0)`/`SleepEx` duram n ms + 1 tique (`RE5_SLEEP_TICK_US`,
  padrão 1000; 0 volta ao sono exato; no Windows o tique é 0, o `Sleep` já é o real).
  `test_kernel32` (`test_sleep`: conta e duração medida, também com `RE5_SLEEP_TICK_US=1000` no
  Windows). Junto: o leitor de logcat do `GameActivity` para no primeiro quadro (antes seguia o
  jogo inteiro, com um `setText` na UI por linha) e a thread principal se anexa à JVM antes de
  receber o nome (o ART a renomeava para `Thread-2`, que o `android_perf.py` contava como
  "outros"); o `android_perf.py` lê clock e uso da GPU da MediaTek (GED, devfreq) e dá o clock
  em MHz com a fração do máximo. **Não medido no aparelho.**
- **Rodada de otimização PC + celular (2026-11-07; usuário: original 179 fps x nosso 133 no PC).**
  Nada medido no jogo ainda; o usuário testa.
  - **CRT sem SSE2 (achado):** o `_get_sse2_info` do CRT (`0x00E7D4FE`) usa o mesmo teste do bit ID
    por `pushfd/popfd` que quebrava o `HasCPUID`; o lift não guarda o bit, o `cpuid` era pulado e
    `__sse2_available` (`0x012B11AC`) ficava 0. O jogo inteiro rodava o CRT de uma CPU sem SSE2:
    `_ftol2` pelo caminho x87 (`0x00E63DB6`, 3,3% da thread principal no perfil de 04/11),
    `_controlfp` sem o MXCSR, memset/memcpy sem a via vetorial. No Windows real a flag é 1.
  - **Overrides novos (`overrides.c`, `config/overrides.txt`):** `0x00E7D4FE` (SSE2 = 1),
    `memset` `0x00E63D00`, `memcpy` `0x00E63EC0` e `memmove` `0x00E69B90` (memmove do host),
    `_ftol2_sse` `0x00E63D80` (cvttsd2si em eax) e `_ftol2` `0x00E63DB6` (int64 truncado em
    edx:eax; 15 chamadores diretos, entre eles o limitador de quadro). `difftest_override.py`
    ganhou cenas de memória e um stub que empilha st(0) (com o cache de tradução do Unicorn
    limpo entre cenas e o x87 zerado por caso): **1500/1500 iguais nos 7 overrides**
    (registradores voláteis do cdecl e locais abaixo do esp fora da comparação). Relift: 72.121
    funções, 0 falhas, 2 arquivos regravados.
  - **Lock do HLE gira antes de dormir** (`thread.c`, `RE5_HLE_SPIN`, padrão 2000, 0 = antes):
    no perfil de 04/11 a thread de render passava 9,5% esperando o lock, 6% com ele já livre.
  - **re5vk:** (1) só os 15 render states que entram na chave do pipeline/variante sobem
    `pipe_gen`; Z, stencil, bias, cull, scissor e blend factor só sujam o estado dinâmico e
    `ALPHAREF` o UBO (antes todo `SetRenderState` novo refazia variantes, chave e hash da
    declaração no draw seguinte); (2) cache de descriptor sets por envio (chave = UBOs +
    binding/view/sampler; com ~210 mil `SetTexture`/s quase todo draw fazia
    `vkAllocateDescriptorSets` + `vkUpdateDescriptorSets`); (3) `VkSampler` em cache por slot até o
    próximo `SetSamplerState` (era busca linear com `memcmp`); (4) barreira de fim de passe só com
    os estágios reais (anexos -> fragmento/anexos/cópia), sem segurar o vértice do passe seguinte
    (no Mali é a bolha que a Arm manda evitar); `RE5VK_BARRIER=all` volta à barreira total.
  - **`RE5_PROFILE`** diz, para cada CS disputada, de que ponto do jogo vieram as esperas (até 4
    endereços de retorno): as duas seções do heap que seguram a thread principal (25% do tempo
    parada dela) mudam de endereço a cada execução, e o ponto de chamada é o que diz qual lock é.
  - Pesquisa de Vulkan no Android: `docs/PESQUISA_VULKAN_ANDROID.md`.
  - Evidência: `ctest` 32/32 no Windows (duas rodadas completas), build ARM64 e APK gerados.
    **Pendente:** o `test_kernel32` caiu com SEGFAULT 2 vezes em ~900 execuções (uma no modo
    global dentro do ctest, outra no hle com `RE5_HLE_SPIN=0`, ou seja, também sem o giro novo);
    não reproduziu em 600 voltas seguidas nem sob o gdb. Corrida rara no teste ou no runtime, a
    investigar.
- **Rodada de 10/11 no branch `android` (commits `62af2332`, `40ce4f5d`, outra IA), revista em
  11/11.** Usuário: **nenhuma diferença de desempenho** e, no re5vk, **lixo de textura e sombras
  quebradas só no ARM**. Nada daquela rodada foi medido no aparelho. Revisão do código:
  - **`RE5_QUERY_LAG=2` virou padrão no Android** (`d3d9.c`). O evento é a cerca do jogo: respondendo
    "pronto" antes da GPU acabar, o jogo reescreve por `Lock(NOOVERWRITE)` trechos de vertex/index
    buffer que a GPU ainda lê (o re5vk entrega a memória viva nesse Lock, `vk_res.c`
    `buffer_lock`). Só o Android tinha o padrão novo. **Volta a desligado em toda plataforma**
    (`RE5_QUERY_LAG=<n>` continua para teste).
  - **Oráculo TBDR (`vk_tbdr.c`, `STORE_OP_DONT_CARE`) ligado por padrão.** Prevê pelo quadro
    anterior se um anexo será lido e só aprende depois de já ter descartado; a chave do passe é
    alvo + ordem no quadro, que muda quando o passe é dividido (textura nova no meio) ou quando uma
    sombra não é refeita todo quadro. É o `DONT_CARE` na profundidade reaproveitada já revertido em
    07/11. **Desligado por padrão; `RE5VK_TBDR=1` liga** para o A/B. Desligado, o `prepare` nem
    percorre os sub-recursos das texturas (antes, toda textura de todo draw, na thread de render).
  - **Layouts ótimos (`vk_draw.c`):** imagem amostrada e presa como anexo no mesmo draw (desenhar no
    mip 0 lendo a imagem, profundidade presa e lida) ia ao descritor em `GENERAL`, mas só o
    sub-recurso do anexo mudava de layout; os outros mips/faces ficavam em
    `COLOR_ATTACHMENT`/`SHADER_READ_ONLY`, sem barreira. Na AMD o layout quase não importa; no
    Adreno (UBWC) e no Mali (AFBC) a leitura com layout errado sai como lixo. Agora esses
    sub-recursos vão a `GENERAL` (com barreira) antes do passe, e o passe aberto se divide se
    faltar alguma. Escolha em `vk_layout.c` (`re5vk_layout_pending`), teste `test_vk_layout`.
    `RE5VK_LAYOUT_GENERAL=1` continua voltando ao modo antigo (tudo em `GENERAL`).
  - **UBO depois de flush (`upload_ubos`):** se o anel do PS enchia e mandava o envio, o bloco do VS
    devia ser refeito no anel novo, mas a condição (`&& vs_dirty`, sempre 0 ali) nunca deixava; e
    depois do flush de `re5vk_alloc_set` nenhum dos dois era refeito (o set apontava para o anel do
    envio anterior). Agora os dois são refeitos no envio novo.
  - **O commit `2737cb77` ("configura branch android e corrige build NDK/Gradle") tinha desfeito
    a rodada de 07/11 no runtime**, sem dizer na mensagem (veio de uma árvore anterior ao
    `df54862a`): overrides do CRT (`0x00E7D4FE` SSE2, memset/memcpy/memmove do host, `_ftol2` e
    `_ftol2_sse`), giro do lock do HLE (`RE5_HLE_SPIN`), `Sleep(n)` = n ms + 1 tique fora do
    Windows (a thread de som do A54 gastava 42-82% de um núcleo grande girando 1,8x mais), pontos
    de chamada das seções no `RE5_PROFILE` e o `test_sleep`. O `difftest_override` do `ctest`
    estava vermelho no branch por isso (exit 5: override ausente). **Restaurados iguais ao
    `master`** (`kernel32_sync.c` mantém o `yield; isb` do `62af2332`); o resto daquele commit
    (link do NDK, Gradle, cópia do exe no `GameStorage`) fica. Exige relift (`run_lift.py lift`):
    o código gerado local não chamava os overrides do CRT, nem no PC nem no Android.
  - Sem mudança: afinidade (o atalho "sem núcleo pequeno" só vale com o cluster mais lento a
    2,6 GHz ou mais; não pega o 8 Gen 2 nem o Exynos 1380), `yield; isb` no giro, `-mtune=generic`,
    cache de estado dinâmico.
  - **Visual e fps: não testados no aparelho.** A/B pelo `re5_env.txt` (launcher, Avançado):
    `RE5VK_TBDR=1`, `RE5_QUERY_LAG=2`, `RE5VK_LAYOUT_GENERAL=1`, um de cada vez.
- **Medida do fps baixo no celular (11/11; o Edge 40 Neo, Dimensity 7030, roda melhor que os
  outros aparelhos):**
  - **O HUD enganava sobre a CPU:** a porcentagem é a CPU do processo dividida por todos os
    núcleos; num aparelho de 8 núcleos a thread principal no limite aparece como ~12%. Agora o HUD
    mostra também a thread mais ocupada em % de um núcleo e o nome dela
    (`HudPrefs.busiestThread`, `/proc/self/task/*/stat` a cada segundo): `15% CPU · máx 98% re5-main`.
  - **re5vk com `RE5_FPS_LOG=1`** (`re5vk.c`, `timing_tick`): uma linha por segundo com os ms em que
    a CPU ficou parada em `vkAcquireNextImageKHR`, nas fences dos slots, no limite de quadros em voo
    (`RE5VK_LATENCY`), em `vkQueueSubmit`, em `vkQueuePresentKHR` e esperando o mutex do device; e o
    tempo de GPU dos envios por timestamps (`vkCmdWriteTimestamp` no começo e no fim de cada command
    buffer, lido depois da fence, sem esperar; `timestampValidBits`/`timestampPeriod` conferidos, e
    sem timestamps na fila o log diz). Desligado, nada disso roda (nem relógio nem query pool).
  - `scripts/android_perf.py` lê a linha nova e dá o veredito do re5vk: GPU no limite (`gpu_ms` ≥
    850 por s), CPU esperando fence com GPU folgada, apresentação, ou limite antes do Vulkan.
    Teste em `tests/python/test_android_perf.py`.
  - Já existiam: ADPF (`perf_hint.c`, fase A2), CPU por thread e clocks no `android_perf.py`, log da
    swapchain (modo e número de imagens).
- **Volta parcial (11/11, depois do primeiro APK da revisão):** usuário: fps do re5vk "muito abaixo
  do normal", lixo igual, HUD "CPU 15% · máx 99%". `RE5_QUERY_LAG=2` volta a ser padrão no Android
  (o jogo girava no `GetData` com o lixo igual: não era a causa). No Android o re5vk volta ao modo
  de layouts de até 10/11 (`RE5VK_LAYOUT_GENERAL` padrão 1 lá, `=0` liga os ótimos;
  `re5vk_layout_general_choice`, `test_vk_layout`), e a barreira global de fim de passe limpa a
  "escrita pendente" dos anexos (sem isso o modo GENERAL dividia passes à toa). HUD: clock da GPU
  do Exynos vinha em kHz ("949000 MHz").
- **Medida no A54 (SM-A546E, Mali-G68, Vulkan 1.3.219, BC não; 11/11, re5vk, Game Mode
  performance, `RE5VK_LATENCY=1` do launcher, benchmark fixo do jogo a 800x600; logs em
  `work/android/a54_1111_*`):** `android_perf.py` 141 s: fps médio 29,5, mediana 19,4, p10 12,7.
  **GPU no limite:** timestamps 28,8 ms de GPU por quadro em média e ~960-980 ms por segundo nos
  trechos de cena (15-25 fps); `gpu_busy` médio 80%, clock 98% do máximo. CPU folgada: re5-main 39%
  de um núcleo (pico 77%), `g00457C60` 34%; esperas do re5vk curtas (fence 1,5 ms, em voo 0,07 ms
  por quadro); o resto é `vkQueuePresentKHR` esperando a GPU (9,5 ms). Os 99% de uma thread no HUD
  são de carregamento (`lock_ms` ~900). Captura: cena do benchmark quase preta com faixas (o
  sintoma de 06/11 no Mali, "cena escura"), não algo novo de 10/11.
  **Mesmo benchmark com a DXVK** (`work/android/a54_1111_dxvk_*`, 146 s): fps médio 17,5, mediana
  16,1, p10 12,9; **imagem certa** (captura com a cena clara); GPU 72% ocupada com clock médio de
  **233 MHz, 25% do máximo** (o governador não sobe, como em 07/11); Present 29,8 ms do quadro de
  57 ms; re5-main 27% de um núcleo. Comparação: fps parecido, mas o re5vk precisa do clock máximo
  para chegar lá: ~3-4x mais trabalho de GPU por quadro que a DXVK (aproximação: ocupação x clock x
  tempo do quadro). A ponte não passa latência à DXVK (o "quadros em voo" do launcher é só
  `RE5VK_LATENCY`).
- **Fps baixo no celular com CPU e GPU folgadas (11/11, A54, DXVK, benchmark variável roteirizado
  por `scripts/android_trace.py`; Edge 40 Neo do usuário: ~30 fps com a thread máxima em 60%; os
  outros aparelhos, <25).** Evidência em `work/android/a54_dxvk_*` (traces do Perfetto, logcat):
  - Perfetto (`scripts/android_trace_report.py`): núcleos grandes ~50% ocupados; a principal dorme
    58% do tempo, e as esperas longas (~38 ms, uma por quadro) terminam com a `dxvk-submit`, que
    dorme 95% esperando o driver do Mali. Afinidade conferida no aparelho: só a principal e a de
    render ficam em 4-7; workers, DXVK e driver em 0-7 (nada herdou a máscara).
  - Esperas do jogo (`re5_k32_wait_report`, novo, com `RE5_FPS_LOG`): a principal dorme só
    ~140 ms/s em `WaitFor*` e quase nada em seções críticas; o resto é o `Present`.
  - **Patch de medida na DXVK** (`android/dxvk/re5_present.py`, aplicado pelo `prepare.py`):
    `vkQueuePresentKHR` leva o quadro inteiro (~51-75 ms, 965-990 ms por segundo) em todos os
    modos; a principal espera o present anterior 540-640 ms/s; o acquire e a latência, ~0.
  - Tentativas, todas **sem ganho de fps** (12-16 fps no mesmo trecho): `DXVK_RE5_PRESENT_DEPTH=2`
    (a principal passa a esperar a latência de quadros, 550-600 ms/s; GPU 58%, 226 MHz);
    `DXVK_RE5_PRESENT_QUEUE=1` (present na 2ª fila gráfica do Mali, que tem 2, numa thread
    `dxvk-present`: GPU 70%, clock médio 244 MHz, máx 552); FIFO por `d3d9.presentInterval=1`
    **não aplicado** (a DXVK não leu o `DXVK_CONFIG_FILE`; inconclusivo).
  - GPU: governador `Interactive`, 49 °C (sem limite térmico), teto 845 MHz; fica em 221-244 MHz
    com 58-70% de ocupação. O re5vk, com GPU ~98% ocupada, chegou a 949 MHz: o governador sobe
    só com carga contínua.
  - Padrão instalado: o original (`DEPTH=1`, sem 2ª fila); as chaves ficam para A/B. A `.so` da
    DXVK foi refeita com o NDK 27 do Unity (`android/dxvk/CMakeLists.txt` ganhou
    `-lc++_static -lc++abi`); a árvore preparada (`build/dxvk-android/src`) tinha patches mais
    novos que o `prepare.py` (aviso do sRGB com formato/uso): divergência a reconciliar.
  - `kernel32_sync.c`: o contador de esperas iniciava o mutex sem proteção contra duas threads
    (corrigido com CAS). Uma rodada caiu no `ExitProcess` (`pthread_mutex_lock` em mutex
    destruído, na thread Java do SDL): o roteiro errou o menu e o jogo saiu; a queda na saída não
    foi investigada.
- **ADPF com duração de GPU (12/11, `perf_hint.c`, `d3d9.c`):** a ponte mede sempre o tempo dentro
  do `Present` do host; no Android 15+ (`APerformanceHint_reportActualWorkDuration2` e
  `AWorkDuration_*`, todos por `dlsym`) cada quadro vai ao ADPF com total, CPU (total menos a espera
  no Present) e GPU (a espera no Present, que no Mali é esperar a GPU). Sem a API, ou com o sistema
  recusando o relato, volta ao relato antigo (só o total); `RE5_PERF_GPU=0` desliga. Conta em
  `re5_perf_split`, teste em `test_perf_hint`. `ctest` 37/37 (difftest_cpu pulado).
  **Medido no A54 (12/11, DXVK, benchmark roteirizado, `work/android/a54_dxvk_gpuhint*`):** o
  sistema aceita o relato (nenhuma recusa), mas **não muda nada**: clock médio da GPU 246 MHz com e
  sem, ocupação 67% x 75%, 12-16 fps nos dois. Fica ligado (sem custo e sem erro); não é a saída.
- **re5vk `RE5VK_SRGB=0` no A54 (12/11, `work/android/a54_re5vk_srgb*`):** GPU 66% a 393 MHz
  contra 96% a 949 MHz com sRGB (~3,5x menos trabalho de GPU), mas o fps não subiu (~13 x ~16: o
  governador baixou o clock junto), e a captura saiu preta a 3,8 fps com o `mali-compiler` a 55%
  (pipelines novos compilando, ou erro visual: não separado). **Não vira padrão.**
  - Pedido de 12/11 (texto de outra IA): opção OpenGL no app não entra (não há tradutor D3D9 ->
    GLES; escolhê-la abortaria); layouts ótimos e oráculo TBDR continuam desligados no Android
    (geravam lixo); `RE5VK_SRGB=0` como padrão no re5vk só depois de medir no A54.
  Próximo: A/B de custo de GPU
  (DXVK x re5vk; `RE5VK_SRGB=0`, imagens mutáveis sem AFBC; `RE5VK_LAYOUT_GENERAL=0`;
  `RE5VK_TBDR=1`) no mesmo trecho, e o quadro escuro.
- **re5vk: correções só do Android a partir de uma revisão externa (12/11).** Pedido do usuário:
  nada muda no PC. Tudo está em `#if defined(__ANDROID__)` ou com padrão ligado só no Android; no
  PC o SPIR-V gerado e o comportamento do backend ficam iguais (o teste confere que, sem a
  variável, nenhuma instrução nova aparece).
  - **Guarda de NaN/Inf no DXSO (`vk_dxso.c`, `RE5VK_NANGUARD`, padrão 1 no Android):** o `_sat`
    e o `finite_f` usavam `FClamp`, indefinido com NaN no SPIR-V (a AMD dá 0, o Mali pode
    propagar); `exp`/`expp`, `pow` e o `lit` não tinham limite (`pow(0, <0)` e `exp` grande davam
    +Inf). Agora `_sat` usa `NClamp` (NaN -> 0) e `finite_f`, `exp`, `pow` e `lit` passam por
    `OpIsNan` + `NClamp` (NaN -> 0, Inf -> +-FLT_MAX); `lit` ganha `pow(y, 0) = 1`. Alvo: a cena
    escura com faixas no Mali. `RE5VK_NANGUARD=0` desliga para o A/B.
  - **Render targets sem `MUTABLE_FORMAT` (`vk_res.c`, `RE5VK_RT_MUTABLE=1` volta):** o par sRGB
    deixava todo RT BGRA8/RGBA8 mutável, o que tira o AFBC do Mali (e o UBWC em parte dos Adreno)
    justamente onde há mais banda; o `RE5VK_SRGB=0` acima mediu ~3,5x menos trabalho de GPU, mas
    tirava o sRGB também das texturas. Agora só texturas comuns têm o par. Se um RT sem o par for
    amostrado com `D3DSAMP_SRGBTEXTURE`, sai um aviso no log (uma vez) em vez de errar a gama calado.
  - **`VkImageFormatListCreateInfo` em Vulkan 1.1:** a lista ia na criação da imagem sem
    `VK_KHR_image_format_list` habilitada (uso inválido em Adreno/Mali 1.1). Agora a extensão é
    pedida quando existe e, sem ela nem 1.2, a lista não vai (`vk_device.has_fmt_list`).
  - **`RE5_QUERY_LAG` x `NOOVERWRITE` (`re5vk.c`, `latency`):** o atalho do `d3d9.c` dá como pronto
    o evento emitido n Present atrás; isso só é verdade se o Present n-1 depois do `Issue` já
    esperou aquele envio, ou seja, com `RE5VK_LATENCY <= n-1`. Com o padrão (lag 2, latência 3) a
    CPU podia reescrever vértices que a GPU ainda lia (candidato ao lixo de geometria). No Android
    a latência agora é limitada a `lag-1` (1 com o padrão), com linha no log;
    `RE5VK_LATENCY_UNSAFE=1` tira o limite para o A/B de fps.
  - **Barreira de fim de passe (`vk_draw.c`, só com `RE5VK_LAYOUT_GENERAL=1`, o padrão do
    Android):** passa a incluir `VERTEX_SHADER_BIT` no destino (textura escrita num passe e lida
    no vertex shader ficava sem dependência).
  - **`Clear` em sequência (`vk_draw.c`):** `Clear(TARGET)` e depois `Clear(ZBUFFER)` antes do draw
    agora se juntam no mesmo `loadOp CLEAR` (antes o segundo abria o passe e virava
    `vkCmdClearAttachments`, carregando os tiles).
  - **Evidência desta sessão:** `cmake --build build/android-arm64 --target re5_runtime` sem erros;
    o runtime do host (caminho do PC) também compila; `ctest` do host 38/38 (`difftest_cpu`
    pulado), com o teste novo `vk_dxso_nanguard` (mesmo binário com `RE5VK_NANGUARD=1`: `ps_nan`
    com `exp`, `lit`, `pow` e `mov_sat` gera `OpIsNan` e `NClamp`); as duas formas passam no
    `spirv-val` do NDK 30 (`RE5_SPIRV_VAL`). Uma rodada anterior do `ctest` teve o `kernel32`
    vermelho (`test_kernel32.c:268`, dono da seção crítica) e a seguinte passou: a corrida rara já
    anotada acima, em código que esta rodada não tocou.
  - **Não medido no aparelho:** visual (cena escura, lixo) e fps/GPU no A54 e no Adreno. A/B pelo
    `re5_env.txt`: `RE5VK_NANGUARD=0`, `RE5VK_RT_MUTABLE=1`, `RE5VK_LATENCY_UNSAFE=1`.
  - Fora desta rodada (revisão aponta, ainda aberto): `OpVariable`/`OpLoad`/`OpStore` por
    registrador no DXSO (sem otimização SPIR-V), `STORE_OP_STORE` em todo passe sem um grafo do
    quadro, refcount não atômico, `Lock(DISCARD)` sem zerar memória reaproveitada.
- **`spin_pause` (A/B 2026-11-03):** 47 laços de espera com pausa de CPU; usuário, mesmo
  benchmark: 89,2 com contra 90,1 sem. Empate; fica desligado.
  - Os acessos do `cpu.h` recebem `re5_gaddr` por `_Generic`; um `uint32_t` continua truncado.
  - Há faixas de guarda de 2 GiB sem acesso em volta do guest.
- **`flags_sub_m`:** ZF = `a == b`, e OF = SF ^ (a <ₛ b) quando os dois estão vivos. É a mesma
  conta bit a bit, conferida exaustivamente em 8 bits e por amostragem em 16 e 32.

Evidência:

- **Testes:** ctest 30/30, incluindo o `difftest_cpu` contra o Unicorn. No `difftest_func`, 9
  das 10 funções dão 670/670. A 10ª, `0x00E68C70`, para numa chamada indireta para fora do fecho,
  e o mesmo acontece com as opções desligadas.
- **Variant benchmark do usuário:** **74 fps sem crash** (`re5_x87b`).
- **Dias diferentes:** 57–60 fps nas versões anteriores, mas o limite de energia STAPM do 5700U
  derruba o fps com o tempo, então números de sessões diferentes não se comparam.

### Otimização do código gerado: -O2 (2026-10-22)

`scripts/bench_re5.py` roda o benchmark variável sozinho (`RE5_INPUT_SYNC=titlelogo`
+ `RE5_INPUT_SCRIPT`, fps por segundo com `RE5_FPS_LOG=1`). Base `-O1`: mediana 42,8 fps
(p10 35,9) em 356 s. `-O2` (`-DRE5_GENERATED_OPT=-O2`, build 19 min contra 11):
nas mesmas áreas, sem ganho medível (área 1 ~50-60 fps nos dois), e as duas execuções
pararam no meio (`ExitProcess(0)`, uma sem causa no log). Padrão continua `-O1`.

### Colisão: escada como parede, personagem caindo (aberto, 2026-10-22)

Relato do usuário: em duas escadas (capítulo 1-1 e benchmark variável) há uma
"parede invisível" (com dano ele sobe um degrau e volta), no benchmark o personagem
cai e levanta em laço e não passa de um container. O jogo original (mesmo código:
mesmo `.text` do `clean.exe`) passa por tudo. Descartado, com medida:
- tradução de instrução: `scripts/difftest_cpu.py`, 7.174/7.174 casos iguais ao
  Unicorn (com NaN/inf/-0/subnormais);
- matemática do CRT: `scripts/difftest_func.py` (função inteira no Unicorn x C, com a
  imagem mapeada): as `__libm_sse2_*` que o jogo chama (`0x00E64BED`, `0x00E66572`,
  `0x00E66E1A`, `0x00E679E6`, `0x00E67EE5`, `0x00E68331`, `0x00E65200`, `0x00E646AD`,
  `0x00E6476B`, `0x00E64923`) bit a bit iguais em 670 entradas cada;
- fronteiras do catálogo: só 3 inícios de função no meio de uma instrução, benignos;
- precisão do x87: só o CRT (`pow`/`exp`/`log`) muda a palavra de controle.
Próximo teste: `RE5_GUEST_LOCK=global` (threads do jogo uma por vez). Lacunas do
catálogo fechadas no caminho: `0x00E69D1C` (benchmark variável) e `0x00C212D0`, mais
~1.150 alvos de chamada constantes que estavam fora do catálogo.

2026-10-23:
- FTZ/DAZ por padrão: toda thread do guest nasce com MXCSR 0x9FC0 e o SSE do host
  (FPCR.FZ no ARM64) com os dois bits (`re5_guest_mxcsr_default`, `RE5_FTZ=0` volta
  ao 0x1F80 do Windows; D9 atualizada). Visa a queda de fps por subnormais. Não deve
  mudar a colisão em si: o jogo original roda sem FTZ e colide certo. Testes:
  `dispatch` e `x87` verificam o 0x9FC0 e o produto subnormal zerado; ctest 19/19
  (sem o `difftest_cpu` longo, rodado à parte abaixo).
- Tracepoints do filtro do Havok (`config/tracepoints.txt`). A vtable do
  hkpGroupFilter (0x0105BD44) mostra que toda variante de `isCollisionEnabled` chama o
  núcleo `0x00D99740(hkBool *res, infoA, infoB)`; raio x collidable `0x00D99A40`, raio
  x subshape (MOPP) `0x00D997F0`, collidable x collidable `0x00D99A10`, mais os
  callbacks de broadphase dos raycasters (`0x00DA5170`, `0x00DA5A60`, `0x00DA7E20`).
  A saída do trace agora mostra `*eax` (o hkBool devolvido por ponteiro). O
  `0x00D36BD0` (nome do RTTI "hkpRayCollidableFilter") é o destrutor, não um filtro.
  Liftados: 17 funções rastreadas, 1 falha de lift já conhecida (`0x0094818B`, MMX).
- Auditoria 32->64: `difftest_cpu.py --per-group 3 --seeds 5 --special 0.35` em
  SSE/x87 (466 codificações, 2.286 casos): SSE sem divergência; 8 casos x87, todos de
  borda (`fsin`/`fptan` com |x| >= 2^63, que o x87 devolve intacto com C2; `fsubr st(4)`
  lendo registrador vazio do próprio harness). Nenhum prefixo LOCK no código do
  catálogo (os Interlocked* vêm do kernel32 HLE); os 57 `xchg` em memória são dados
  desmontados. O jogo cria o device com `D3DCREATE_FPU_PRESERVE` (flags 0x56), então
  o x87 de 53 bits do modelo é o mesmo do original.
- O cenário (chão, escada, paredes) NÃO é Havok: é o detector de colisão estática do
  MT Framework ("Static Collision Detector", vtable 0x00F59874, construtor 0x0076E1D0,
  base 0x004B4A20, propriedades em 0x004B5090) sobre malhas SBC1 do estágio. Medido nos
  despejos em jogo (s115, `guest_10`/`capture_*`):
  - `snap_diff.py` nas 6 capturas F11 de 2026-10-22 (os dois personagens jogáveis, que
    usam o movimento 0x00B72FA0, um inimigo 0x009DF110 e o proxy 0x00CFC5E0): 0 bytes
    diferentes do x86 (Unicorn) em todas; `--funcs` (novo) mostra que a chamada passou
    pelo detector (0x004A63E0..0x004BF060, 0x0076E2D0..). A consulta está traduzida certa;
  - `mSlopeDegree` 45 / `mWallDegree` 55, cossenos 0,7071/0,5736: corretos;
  - SbcNum 2 (`s115h_eff`, 25 partes; `s115h_scr`, 3): as 4 seções de cada uma, iguais
    byte a byte ao arquivo do `s115.arc` (2,7 MB e 103 KB). Nenhum objeto tem SBC próprio
    (141 SBC em 70 `.arc`, todos de estágio);
  - `JobThread=1` no config.ini e `RE5_GUEST_LOCK=global`: corrida entre threads fora.
  Conclusão: código e dados de colisão certos; o defeito está num estado que o jogo
  monta em execução (tempo/entrada/ordem de inicialização) e que só uma referência do
  jogo original mostra. Próximo passo: despejo completo (heap) do original pelo
  `tools/re5_logger` no mesmo formato `.bin/.map` e diff das estruturas acima.
- Entradas da consulta (`snap_diff.py --watch` novo, captura 1, personagem `0x185AAD40`
  descendo a escada do s115): `cUnit::mDeltaTime` (+0x10) 0,6146 (≈49 fps, base 30; os
  5,9/6,5 dos despejos F10 são o quadro após a pausa do despejo); a entrada do detector
  `0x0076FB90` recebe a máscara 0x3FFFFF00 (a do construtor); varredura da posição atual
  (`+0x30`) até o alvo, com subida de ~5,5 (`+0x11D0` vs `+0x1170`) e sonda de descida de
  15; normais tocadas (0,90; 0,43) (quina) e (0,49; 0,87) (rampa de 29°); pedido 7,3 cm,
  andou 6,19 (`+0x1400` = deslocamento do quadro); sonda de chão `0x0076E2D0` de +30 a -15.
  Nada zerado nem absurdo. A tabela MtDTI do personagem (`0x00B59B10` -> `0x00433D70`) não
  publica altura de degrau, máscara nem posição anterior. Falta o quadro que falha (subindo):
  `RE5_CAPTURE=00B72FA0` + `RE5_CAPTURE_N=2` (novo) no `executar_recompilado.bat`.
- Quadro travado na escada (2026-10-23, `work/dump/escada_20261023/capture_1`, personagem
  `0x188FE1D0`, vt 0x0101DA00, parado em (527,9; -133,2; 227,0), `mDeltaTime` 3,2): 0 bytes
  diferentes do x86. O pedido de movimento chega SEM componente horizontal: alvo `+0x1170` =
  posição, varredura do detector só vertical, apoio na rampa (normal 0,49/0,87); o proxy do
  Havok recebe velocidade (0; -3,135; 0) (só o empurrão para baixo) e termina apoiado
  (`m_up` (0,1,0), `maxSlopeCosine` = cos 90°). Nenhuma colisão bloqueia: a intenção de
  andar já vem zerada da lógica do personagem/animação, antes de 0x00B72FA0.
- Co-op/"Network Selection: LOCAL" parava em `ISteamNetworking005::#1` (D8, chamado de
  0x00414005, IsP2PPacketAvailable no canal 0x389). ISteamNetworking005 implementado como
  Steam offline sem pares (métodos 0-21; o jogo usa 0-9); teste `steam_api` estendido.
- **Sistema de Deterministic Replay & Trace Diff (TAS Lockstep)** implementado:
  - Formato binário `FrameTracePacket` de 128 bytes (`runtime/include/re5/trace_packet.h` e
    `tools/re5_logger/include/trace_packet.h`): grava `deltaTime`, `inputStick`, `pos[3]`,
    `oldPos[3]`, `moveVec[3]`, `collisionFlags`, `filterMask`, `stepHeight`, `slopeCos`,
    `wallCos` e `playerStructCRC32` na entrada e na saída de `0x00B72FA0`.
  - Relógio determinístico cravado em 60.0 FPS (`QueryPerformanceCounter`, `timeGetTime`,
    `GetTickCount` com semente fixa) tanto na DLL proxy `dinput8.dll` do original quanto no
    runtime HLE do recompilado (`kernel32.c`, `winmm.c`).
  - Injeção de input TAS (`xinput1_3`): quadros 0..120 neutros, 121..600 com analógico 100%
    à frente (`wThumbLY = 32767`), ativado pela tecla F7.
  - Transplante de coordenadas (`snapshot_s115.json`): salva posição inicial ao acionar F7 no
    original e sincroniza Chris no recomp para a mesmíssima coordenada de partida.
  - Script diferencial `scripts/trace_diff.py` com diagnóstico automático dos Cenários A, B e C;
    5 testes unitários em `tests/python/test_trace_diff.py` (52/52 testes Python verdes no ctest).

### Ponte D3D9 (etapa 4.2, decisão D4)

- `scripts/gen_d3d9_bridge.py` lê a ordem das vtables do `d3d9.h` da DXVK native
  (`third_party/`, fixo) e gera, no build, `re5_d3d9_methods.inc`: 297 métodos em 15
  interfaces, bytes de pilha stdcall (`4 * (argumentos + this)`), IIDs e **217
  repassadores automáticos** para os métodos de tipos planos (escalares, `float`,
  ponteiros para estruturas sem ponteiros/handles, objetos de entrada e de saída).
  Tipo que o gerador não conhece derruba o build.
- `runtime/src/win32/d3d9.c`: objeto-sombra de 16 bytes no guest (`[vtable][handle
  RE5_H_COM][tipo]['D3D9']`), uma vtable de thunks por interface; mesmo objeto do
  host = mesmo objeto do guest (hash); contagem de referências do objeto-sombra.
  À mão: `IUnknown`, `CreateDevice`/`Reset`/`GetCreationParameters`
  (`D3DPRESENT_PARAMETERS` e `D3DDEVICE_CREATION_PARAMETERS` com HWND de 32 bits),
  `Present` (solta o lock do guest), `SetPrivateData`, `Lock/Unlock` de vertex/index
  buffer (sombra persistente na memória do guest, copiada no `Unlock`) e
  `LockRect/UnlockRect` de textura, cubo e superfície (bloco por trava com o pitch do
  host; tabela de formatos, DXT por blocos). O resto (`GetNPatchMode`, `GetDC`,
  `LockBox`, swap chains adicionais, `GetAdapterMonitor`...) aborta com
  `Interface::Método sem implementação`.
- `runtime/src/gfx/d3d9_host.c`: no Windows, `d3d9.dll` x64 (ou `RE5_D3D9_DLL`, p.ex.
  o do DXVK) e o HWND nativo da janela SDL2; no Linux/Android, `dlopen` da
  `libdxvk_d3d9.so` (`RE5_D3D9_LIB`) com `DXVK_WSI_DRIVER=SDL2` - **escrito, ainda
  não compilado nem rodado** (ver lacunas).
- `CreateDevice` acrescenta `D3DCREATE_FPU_PRESERVE` (o RE5 já o pede: flags 0x56),
  para o Direct3D do host não mexer no x87 da thread do host.
- 2.6: depois do `CreateDevice` o laço passou a parar, uma volta por vez, nos alvos
  das 6 tabelas de salto da rotina de cópia em `0x00E63EC0` (`rep movsd` + saltos por
  alinhamento), que o catálogo não achava. As 30 entradas foram lidas do binário; as
  21 que faltavam foram semeadas de uma vez (as outras 9 o laço já tinha achado).
  `work/runtime_seeds.txt` tem 35 sementes distintas.

### Backend Vulkan próprio e medida da A0 (2026-10-30, em andamento)

- Projeto em `docs/PROJETO_VULKAN_NATIVO.md` (PC e Android, mesmo código). Decisão: **não
  começar o backend agora**. No PC o teto medido é pequeno: no mesmo dia (28/10), DXVK 2.6.2
  com mediana de 63,7 fps contra 68,7 do D3D9 nativo da AMD (`work/bench/cpu-dxvk-262`,
  `cpu-native-d3d9`). O Android não tem medida ainda.
- Medida pronta, **ainda não rodada no aparelho** (sem celular no `adb` nesta sessão):
  - `d3d9_ms` e `present_ms` na linha `fps` do `RE5_FPS_LOG`.
  - CPU por thread no Linux/Android (`/proc`, grupos jogo/dxvk/driver).
  - Threads `dxvk-*` nomeadas na DXVK native (`android/dxvk/prepare.py`).
  - Linha duplicada no logcat corrigida (`log.c`).
  - `scripts/android_perf.py`, com teste em `tests/python/test_android_perf.py`.
- Compilado para ARM64 (NDK 30, `build/android-arm64`); a `libdxvk_d3d9.so` foi refeita com os
  nomes de thread. ctest 30/30 no Windows (árvore com o stub do código gerado). O `steam_lan`
  falhou 2 vezes em 3 corridas da suíte inteira e passa sozinho: é instável, não vem destas
  mudanças.

### Renderizadores nativos vkadreno/vkmali: base nova (2026-11-12, em andamento)

- Decisão D10 (`docs/ARQUITETURA.md`). Código em `runtime/src/gfx/vkn/`: `VulkanContext`
  (vk-bootstrap v1.4.363), `VulkanMemory` (VMA v3.5.0, destruição adiada por serial, anel de
  staging, importação de memória do host por `vmaCreateDedicatedBuffer`), `IRenderer` com
  `DxvkRenderer`, `NativeVulkanRenderer`, `AdrenoRenderer` e `MaliRenderer`; fachada C em
  `re5/renderer.h`. Dependências vendorizadas em `third_party/vk-bootstrap` e
  `third_party/VulkanMemoryAllocator` (com as licenças MIT).
- Evidência (Windows, MinGW, `build/host-tests`): `ctest` 40/40 (difftest_cpu pulado, como
  antes). `vkn_policy` cobre a política de load/store e o seletor `RE5_GFX`. `vkn_gpu` roda numa
  GPU de verdade sem janela (Intel UHD, Vulkan 1.4.312, `RE5_VKN_ANY_GPU=1`): uploads, importação
  de memória do host, 6 quadros com o oráculo TBDR (profundidade em STORE no 1º quadro e
  `DONT_CARE` no 6º; a cor lida fica STORE), clear no meio do passe, framebuffer descartado com a
  imagem e nenhum vazamento no fim. Camadas de validação da Khronos não estão instaladas
  nesta máquina: **validação não verificada**.
- **Seletor ligado (mesmo dia):** `d3d9_host.c` lê `RE5_GFX` pelo seletor (`re5_parse_gfx_mode`
  e `re5_gfx_mode` delegam a `re5/renderer.h`; `host_create9` chama `re5_renderer_create_d3d9`
  nos nativos). Launcher: `GpuInfo.java` (nó `/dev/kgsl-3d0` ou `/dev/mali0` primeiro) mostra só
  o nativo da GPU do aparelho e migra a preferência `re5vk` salva para `vkadreno`/`vkmali` (ou
  DXVK). Traduções novas em `scripts/android_i18n.py` e `assets/i18n`. `test_d3d9` cobre os
  nomes novos e a recusa de `re5vk`. `ctest` 40/40.
- **APK (mesmo dia):** build limpo do `libre5.so` com NDK 30.0.16248370
  (`build/android-arm64-ndk30`, `--clean-first`, 524 passos, sem erro); runtime e `vkn` em `-O2`
  (RelWithDebInfo), código gerado em `-O1` (o `-O2` não teve ganho medido em 22/10). `libre5.so`
  sem símbolos: 77,1 MB. Gradle `clean assembleDebug` (JDK do Android Studio) ->
  `android/app/build/outputs/apk/debug/app-debug.apk`, 52,4 MB. A `libdxvk_d3d9.so` não foi
  refeita (sem `glslang` nesta máquina): é a de 11/11. **Não instalado em aparelho.**
- **Device D3D9 portado (mesmo dia):** `runtime/src/gfx/vk` usa as classes pela ponte C
  `runtime/src/gfx/vkn/vkn_bridge.h` (implementada em `renderer.cpp`):
  - instância, superfície, GPU, device (EDS1+EDS2 obrigatórios, instância 1.3 quando houver) e
    swapchain (identidade como a DXVK, modo pelo `PresentationInterval`, `TRANSFER_DST` só se a
    superfície aceitar) pelo `VulkanContext`;
  - buffers e imagens por `vmaCreateBuffer`/`vmaCreateImage`; memória do guest (`RE5VK_ZEROCOPY=1`)
    importada em blocos e subdividida com o alocador virtual do VMA. O alocador de blocos próprio
    (`vk_chunk` com lista de livres, `re5vk_mem_alloc`) saiu;
  - passes por `VkRenderPass` + `VkFramebuffer` em cache (posições vazias = `VK_ATTACHMENT_UNUSED`,
    layout inicial = final = o do anexo, framebuffers descartados com a view), pipelines com passe
    compatível. Dynamic rendering saiu.
  - As tabelas de funções do `vk_core.h` não têm mais `vkCreateInstance`, `vkCreateDevice`,
    `vkCreateSwapchainKHR`, `vkAllocateMemory`, `vkBind*Memory` nem `vkCmdBeginRendering`.
  - O oráculo TBDR do `NativeVulkanRenderer` passou a desligado por padrão (`RE5VK_TBDR=1`), como
    no re5vk desde 11/11.
- **Evidência:** `ctest` 41/41 no Windows; `vkn_bridge` (teste em C11) exercita a ponte numa GPU
  real. Jogo no PC (`build/host-tests/re5.exe`, Intel UHD, `RE5_GFX=vkmali RE5_VKN_ANY_GPU=1`):
  - abertura e título corretos (`work/bench/vkn_port/frame_*.png`);
  - benchmark variável com `RE5_FPS_CAP=57`: 177 s, nenhum `[ERROR]`, cena 3D correta
    (`work/bench/vkn_port57/frame_7000.png`, `frame_9000.png`), preso no limite de 57 fps.
  - Sem o limite o menu roda a 120 fps e o roteiro de `bench_re5.py` (que conta Presents) aperta
    as teclas cedo demais: não entra no benchmark. Não é defeito do device, mas impede a medida de
    fps sem limite; **comparação de fps contra a DXVK não feita**.
- Android: `libre5.so` NDK 30 compila; APK refeito (`app-debug.apk` com o `libre5.so` novo,
  sha256 conferido). **Não testado em Adreno nem Mali.**
- **`robustBufferAccess2` no device nativo (2026-11-20, hipótese para o defeito das cabeças,
  ver `docs/RELATORIO_VKNATIVO_CABECA_2026-11-19.md`):** o device pedia só o `robustBufferAccess`
  "v1", com o qual uma leitura fora do buffer (vértice, `c[a0]`) pode devolver qualquer valor de
  dentro do buffer: o desktop devolve 0, Mali/Adreno podem prender no limite. A DXVK exige
  `VK_EXT_robustness2`. Agora `VulkanContext` liga `robustBufferAccess2` quando a GPU tem a extensão
  (`ContextCreateInfo::wantRobustness2`, `DeviceCaps::robustBufferAccess2`, campo
  `robust_buffer_access2` da ponte); `RE5VK_ROBUST2=0` desliga para o A/B. A linha `GPU:` do log
  mostra `robust=` e `robust2=`. Evidência: `ctest` 42/42 (difftest_cpu pulado); `vkn_bridge` confere
  o campo contra as extensões do device (Intel UHD: `robust=1 robust2=1`). `libre5.so` NDK 30 e
  `app-debug.apk` refeitos. **Não testado no aparelho; não se sabe se resolve as cabeças.**
  - **A54, mesmo dia (`work/android/a54_robust2_20261120/`, 3 min, `RE5_GFX=vkmali`):** o driver
    Mali r38 **não tem** `VK_EXT_robustness2` (`vkprobe`: robustBufferAccess2 NAO; log `robust=1
    robust2=0`), então o experimento não vale no Mali. E o `RE5VK_DUMP_HEAD=1` mostrou os 4 draws de
    cabeça com o fetch **dentro** do buffer nos dois streams (stream 1 com stride 8): leitura de
    vértice fora do buffer está **descartada** como causa. O TEXCOORD1 do stream 1 vem `FFFF FFFF`
    (NaN em half) em todos os vértices logados: dado do jogo (a DXVK lê o mesmo); pista a seguir no
    tradutor (como o VS usa esse NaN e como o Mali propaga NaN em `min`/`max`/`sat`).
  - Desempenho no mesmo trecho: menu a 60 fps; gameplay a 12-15 fps, **limitado pela GPU** (`gpu_ms`
    ~950 por segundo, ~100 passes de render por quadro, até 33 mil draws/s) com o clock da GPU
    quase sempre em 650 MHz (máx. 949) e os núcleos grandes em ~1,3 GHz de média (máx. 2,4). A
    thread de render do jogo (`g00457C60`) roda 30% e dorme 68% (p90 do sono 41 ms). RAM: PSS
    até 1,8 GB, memória de GPU (`GL mtrack`) até 1,24 GB, nativa ~265 MB; o processo não foi morto.
    O cache de pipelines foi apagado antes: o `mali-compiler` (~5% de um núcleo) pesa nesta medida.
  - **Pista do NaN no TEXCOORD1 (mesmo dia): descartada.** Dos 164 VS de `work/shaders`, o único de
    skinning com 8 ossos e TANGENT (o layout das cabeças: 8 ossos no stream 0, TEXCOORD1+TANGENT no
    stream 1) é o `vs_7ee27055`, e ele **não lê TEXCOORD1**; o NaN do stream 1 não entra na conta.
    Esse VS mistura uma projeção paraboloide (`rcp(x²+y²)`) com a normal por `lrp c7.x`; o `lrp`
    traduzido é `s2 + s0*(s1-s2)` com o mul emulado (0*x = 0), então com `c7.x = 0` o resultado é a
    projeção normal mesmo com Inf/NaN no outro lado. Não é a causa em teoria; falta ver `c7` no aparelho.
    Diagnósticos novos (`vk_draw.c`): `DUMP_HEAD` loga o hash do VS/PS, `c4..c15` e o maior índice
    do draw com o fim do fetch por ele; `RE5VK_SKIP_VS=<hash>[,...]` não desenha com esses VS.
    `ctest`: 40/42 na rodada; `handle_table` passou ao repetir e `kernel32` falha 5 em 15 vezes
    (`test_kernel32.c:268`, seção crítica disputada, `Sleep(1)` médio 14,7 ms na máquina carregada;
    vem das mudanças já presentes em `kernel32_sync.c`, não deste item). APK instalado no A54, **não rodado**.
  - **Rodadas no A54 e no PC (mesmo dia, `work/android/a54_passes_20261120/`, `a54_trace_20261120/`,
    `work/bench/pc_vkmali_*`):** a cabeça é desenhada pelo `vs_7EE27055` (PS `6DDFF540`) no A54 e no
    PC; `c7.x = 0` nos dois (mistura paraboloide desligada); índices dentro de `minv..minv+numv-1` e
    fetch pelo maior índice dentro do buffer nos dois streams. Vertex input e paraboloide descartados.
  - **Os ~100 passes por quadro:** contadores novos no `RE5_FPS_LOG` (linha `passes por s`: motivo de
    cada fechamento, draws por passe, reabertos no mesmo sub-recurso) e `RE5VK_PASS_TRACE=<n>` (rastro de
    um quadro a cada n). No gameplay do A54 (quadros de 102-103 passes) a maioria é legítima: **~7 cadeias
    de mipmap desenhadas nível a nível** (128x128 → 1x1) e cadeias de bloom (200x150 → 25x18), um draw
    cada, mais 19 passes em 800x600; 82 de 103 fecham por `SetRenderTarget` para outro alvo. O contador
    de "reabertos no mesmo alvo" do primeiro APK comparava só a imagem e contava os níveis de mip (os
    "54 por quadro" eram isso); agora compara imagem + nível + camada. **Fechamento adiado**
    (`RE5VK_LAZY_RT`, padrão 1; `=0` volta): `SetRenderTarget`/`SetDepthStencilSurface` só fecham o passe
    no próximo draw/Clear se o conjunto de alvos mudou; o passe guarda referência dos próprios alvos.
    Ganho medido pequeno: 13-16 trocas desfeitas por segundo no A54 e ~1 por quadro no PC. Sem erro no
    benchmark do PC (56,8 fps no limite de 57); **visual no A54 não conferido**. `ctest` 42/42.
    Próximo passo para saber onde vão os ~70 ms de GPU por quadro: timestamps por passe, agrupados por alvo.
- **Faixas nas cabeças: causa achada e corrigida (2026-11-20, A54, Mali-G68 r38).** O driver erra o
  **stride de vértice dinâmico** (`VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE` +
  `vkCmdBindVertexBuffers2`, do extended dynamic state). Evidência, no mesmo aparelho e dia:
  - DXVK 2.6.2 portada (`android/dxvk_262`) com stride dinâmico: **linhas até no 2D**; com o stride no
    pipeline (patch 15 do `prepare.py`, `DXVK_RE5_DYNAMIC_STRIDE=1` volta): **as linhas sumiram**
    (usuário). A 1.9.2b (Vulkan 1.1, stride no pipeline) nunca teve o defeito.
  - Backend nativo no **modo Vulkan 1.1** (`RE5VK_CORE`, padrão 1 no Android; `=0` volta ao EDS;
    `re5_vkn_core_mode` em `vkn_bridge.h`): sem extended dynamic state; cull, topologia, profundidade,
    stencil, depth bias e stride na chave do pipeline (`core_state`, `vk_draw.c`), só os estados
    dinâmicos do núcleo 1.0 no draw, `vkCmdBindVertexBuffers` sem stride. Log: `estado dinâmico: só
    núcleo 1.0`. Usuário: **as faixas na cabeça sumiram**. PC (Intel UHD, `RE5VK_CORE=1`): benchmark
    52 s sem erro, 54,3 fps (limite 57). `test_vkn_bridge` abre o device no modo núcleo; `ctest` 41/42
    na rodada (`x87` falhou uma vez e passou ao repetir).
  - DXVK 2.6.2 no A54, também deste dia: caía em `vkUpdateDescriptorSets` (buffers não ligados com
    `VK_NULL_HANDLE` sem `nullDescriptor`); corrigido com o buffer de reserva (patch 14). Depois disso
    roda, mas com **texto quebrado, tela preta** e uma queda em `IDirect3DDevice9::Present` (SIGSEGV no
    host, processo em 2,5 GB). Não investigado.
- **Otimizações da varredura de 20/11 (`docs/RELATORIO_GPU_CPU_ENGASGOS_2026-11-20.md`), feitas no mesmo
  dia; não testadas em celular:**
  - **Emulação de float e guarda de NaN desligadas por padrão** (`vk_dxso.c`; `RE5VK_FLOATEMU=1` e
    `RE5VK_NANGUARD=1` religam), como na DXVK 1.9.2b. A trava de `rcp`/`rsq`/`log` em ±FLT_MAX continua.
    ALU dos 164 shaders: 82,5 mil → 29 mil. Teste novo (`vk_dxso_floatemu`: `mul` sem `OpSelect` por padrão).
  - **Upload de textura:** recodificação DXT → ETC2 (hash, cache em disco, codificador) fora do lock do
    device (`etc2_encode` em `tex_unlock`); o caminho de command buffer separado passa a valer (testava
    `rt_views`, que existe em toda imagem; agora `vk_image.attach`). PC: 7.250 uploads pelo cb separado e
    1.252 pelo principal num benchmark (antes, 0 e todos).
  - **Espera com giro** (`kernel32_sync.c`, `wait_objects`): até `RE5_WAIT_SPIN` voltas sem o lock antes
    de dormir (padrão 4000 no Android, 0 no PC).
  - **Afinidade** (`perf_hint.c`, `thread.c`): toda thread criada pelo runtime volta à máscara completa
    (`re5_perf_thread_start`; `RE5_WORKER_BIG=1` mantém a herança); a de render só é presa com 3+ núcleos
    grandes (`re5_perf_pin_render`, testado em `test_perf_hint`; `RE5_PIN_RENDER=0/1`).
  - **Modo Vulkan 1.1:** operador de profundidade fora da chave quando o teste está desligado.
  - **Cache de pipelines** gravado numa thread (era síncrono no `Present`); no `Release`, síncrono.
  - **Swapchain do Android no tamanho do back buffer** (`ANativeWindow_setBuffersGeometry`; o compositor
    escala), recriada no `Reset` que muda o tamanho; `RE5VK_SWAP_FULL=1` volta à tela inteira.
  - **DXVK padrão no Android: 1.9.2b** (`libdxvk_d3d9_192b.so`); `RE5_DXVK=2.6.2` escolhe a portada.
  - Evidência: `ctest` 43/43; benchmark no PC (Intel UHD, `RE5VK_CORE=1 RE5_WAIT_SPIN=4000`) 60 s sem erro,
    54,7 fps (limite 57), GPU por quadro 2,03 → 1,64 ms contra a rodada com a emulação. APK gerado.

### Runtime (Fase 3) feito nesta sessão

- `kernel32`: heap (classes de tamanho + arenas de 32 MiB + blocos grandes em região
  própria), `VirtualAlloc/Free`, `Global*`; seções críticas, TLS, `Interlocked*`,
  eventos, mutexes (com nome), semáforos, `WaitFor*`, `CreateThread` (thread do host
  com CPU/TEB/pilha do guest), `SleepEx` + APC; arquivos (`CreateFileA`…`ReadFileEx`,
  busca, diretórios, INI); code pages 1252/437/UTF-8, `GetStringType`, `LCMapString`,
  `CompareString`, `GetLocaleInfoA`; versão (Windows 7 SP1), `VerifyVersionInfoA`,
  tempo, ambiente, startup info, `GetModuleFileNameA`, `GetModuleHandleA` das DLLs
  importadas, `LocaleNameToLCID`. `advapi32`: registro em memória com os valores do
  `BH5AE_install.vdf`. `shell32`: `SHGetFolderPathA` (perfil fixo `C:\Users\Player`
  no VFS). `ole32`: `CoInitialize`; `CoCreateInstance` só recusa o WMI (opcional,
  com aviso) e aborta com o CLSID para o resto. `user32`: `GetSystemMetrics`
  (resolução do host ou `RE5_SCREEN`), `AdjustWindowRect`, `SystemParametersInfoA`.
- Depois do M7 (3ª sessão): `SuspendThread`/`ResumeThread` de thread em execução (a
  thread de som do jogo): com o lock global do guest (D5) ela só roda código do guest
  segurando o lock, então a suspensão vale no próximo ponto em que ela o pegaria
  (`re5_thread_suspend`, testado em `test_kernel32.c`). `SystemParametersInfoA` das
  teclas de aderência/alternância/filtro e do rastro do mouse (o jogo os desliga e
  restaura; estado no runtime, o desktop do host não muda). `winmm`: `timeGetTime`
  no relógio do `GetTickCount`, `timeBegin/EndPeriod`. Rede de uma máquina sem rede,
  coerente com a Steam offline: `ws2_32` (`WSAStartup` 2.2, ordem de bytes,
  `inet_addr`/`inet_ntoa`, `gethostname` = `RE5-PC`, `gethostbyname` só do próprio
  nome e de `localhost` → 127.0.0.1, o resto `WSAHOST_NOT_FOUND`) e `iphlpapi`
  (`GetIfTable`/`GetIfEntry`: só a "Software Loopback Interface 1", sem MAC). Os
  sockets (`socket`, `connect`, `select`...) continuam abortando com o nome. Testes:
  `test_ws2_32.c`, `test_user32.c`, `test_kernel32.c`.
- Lock do guest (D5) justo e com preempção: depois do M8 a janela ficava preta e
  "não respondendo". O `RE5_WATCHDOG=5` (novo: uma linha por thread do guest a cada
  intervalo, com estado do lock, dispatches andados, handler do host e último VA)
  mostrou a thread `0x100C` com o lock o tempo todo (+36 milhões de dispatches em 5 s,
  em `EnterCriticalSection`/`LeaveCriticalSection`) e a principal (`0x1004`), a de
  arquivos (`0x1008`) e duas em `Sleep` esperando o lock com +0. O `CRITICAL_SECTION`
  não é justo; o lock virou uma fila por senha e `dispatch` chama
  `re5_guest_preempt()` a cada 1024 dispatches (2 ms de quantum, só fora de handler).
- A thread da janela também trata as mensagens do Windows dentro das esperas do HLE
  (`WaitFor*` em fatias de 10 ms, `Sleep`, seção crítica ocupada): o watchdog mostrou
  a principal parada em `WaitForMultipleObjects` esperando o carregamento, e fechar a
  janela "não respondendo" dava a saída com código 1 sem log das execuções longas.
- Imports (2026-10-21): console de um processo de janela (`GetConsoleCP`,
  `GetConsoleOutputCP`, `GetConsoleMode`, `WriteConsoleA/W` falham com
  `ERROR_INVALID_HANDLE`), `lstrcpyA`/`lstrlenA`, `oleaut32` (`SysAllocString`/
  `SysFreeString`, BSTR no heap do guest), `ShellExecuteA` (o jogo só abre a página de
  privacidade da Capcom: URL `http(s)` vai para o navegador do host) e `wmvcore`
  (recusa provisória até a 4.5, que agora existe: ver a linha da 4.5).
- Sockets (`runtime/src/win32/ws2_32_sock.c`): ponte para os sockets do host na mesma
  máquina sem rede - o loopback funciona de verdade; `connect`/`sendto` para fora de
  127.0.0.0/8 dão `WSAENETUNREACH`, `bind` em `INADDR_ANY` vira 127.0.0.1 e num endereço
  que não é loopback dá `WSAEADDRNOTAVAIL`. `select`/`__WSAFDIsSet` com o `fd_set` de
  SOCKETs de 32 bits, `ioctlsocket` (`FIONBIO`, `FIONREAD`), opções traduzidas no
  POSIX, e `WSAAsyncSelect` (uma thread do host olha os sockets a cada 10 ms e posta
  na fila do `user32`, com o rearme do Winsock). Usuários no RE5: a classe de socket em
  `0x0041C7xx` e uma biblioteca em `0x00D1Cxxx`, ambas do modo online. Teste:
  `test_ws2_32.c` (TCP e UDP no loopback, `select`, `WSAEWOULDBLOCK`, rede inexistente,
  `FD_ACCEPT` chegando por `PeekMessageW`).
- Gravação de AVI (`runtime/src/win32/avifil32.c`, `avifil32` + `msvfw32`):
  `IAVIFile`/`IAVIStream` são objetos com vtables de thunks, e as funções que no Windows
  só despacham pela vtable fazem o mesmo - é por isso que o IAT tem pares no mesmo
  endereço (`AVIFileReadData` = `AVIStreamSetFormat`, slot 7; `AVIFileRelease` =
  `AVIStreamRelease`). Grava um AVI 1.0 de verdade sem compressão (`hdrl`/`strl`/`movi`/
  `idx1`) pelo VFS. `ICCompressorChoose` não tem diálogo: devolve "Full Frames"
  (`DIB `), o único compressor do runtime e o que o jogo pré-seleciona; outro
  compressor em `AVIMakeCompressedStream` dá `AVIERR_NOCOMPRESSOR`. Teste:
  `test_avifil32.c` (grava 2 quadros e confere a estrutura RIFF no disco).
- Catálogo completo refeito (2026-10-21) com o decodificador novo: 70.724 funções
  (+291 alvos de desvio sem corpo), 840 s; `RECOMP_TODO` 1.509 → 1.353.
- `RE5_D3D9_SHOT=100,1000`: o back buffer desses `Present` vai para
  `RE5_D3D9_SHOT_DIR/frame_<N>.bmp`; o log marca o 100º, 1000º e 10000º `Present`.
- Apresentação em janela por padrão: o Direct3D do host nunca entra em tela cheia
  exclusiva (o RE5 faz `Reset` para tela cheia logo depois do primeiro `Present`), a
  não ser com `RE5_FULLSCREEN=1`; o guest continua vendo `Windowed=0`. Motivo: rodando
  à mão, a tela cheia exclusiva com o jogo travado prendeu o desktop (reinício forçado).
  E a thread dona da janela trata as mensagens do Windows (`SDL_PumpEvents`) a cada
  10 ms enquanto espera o lock do guest (`re5_thread_set_lock_wait_pump`). Medido
  depois (execução de 70 s, `Get-Process re5`): `Responding=True` aos 15/30/45/60 s,
  mais de 1.000 `Present`, e `RE5_D3D9_SHOT=100,1000` gravou os dois quadros: a tela
  "NOW LOADING" do jogo, animada.
- Diagnóstico (3.8): falha do host causada pelo guest imprime o VA do guest, os
  registradores do guest e a trilha de dispatch, no stderr e no `RE5_LOG_FILE`.
- Teste: `tests/unit/test_kernel32.c` (heap, memória virtual, sincronização, threads,
  NLS, versão, tempo, ambiente, arquivos, INI, `ReadFileEx` + APC).

### Lacunas conhecidas (medidas, não estimadas)

- Exceções do guest (SEH, `throw` do C++) não existem: `RaiseException`/`RtlUnwind`
  abortam com o código → etapa 3.6.
- `TlsFree` não zera o slot nas outras threads.
- O guest vive em UTC (`GetTimeZoneInformation` com bias 0).
- O teste diferencial do `lift32_cpu` existe (`scripts/difftest_cpu.py`, etapa 2.2 acima);
  cobre uma amostra das formas de instrução, não cada codificação.
- Proteção de memória é rastreada por região, não por página (`guest_memory.c`).
- Esta máquina tem só o Python 3.11 (o 3.14 foi removido a pedido do usuário em
  2026-10-21; o CMake o achava e ele não tinha `pefile`/`capstone`/`unicorn`). Mudar o
  interpretador regenera o `cpu.h` e recompila todo o código gerado (~11 min).
- Linux x64 e Android ainda não foram compilados nesta rodada (só Windows/MinGW). Isso
  inclui o caminho da DXVK native da ponte D3D9 (`d3d9.c` contra o `d3d9.h` da DXVK
  native, `dlopen` da `libdxvk_d3d9.so`, que ainda não é construída pelo CMake).
- Ponte D3D9: a sombra persistente de vertex/index buffer é a fonte da verdade do
  conteúdo; se o guest soltar a última referência de um buffer ainda ligado ao device
  e pegá-lo de volta (`GetStreamSource`), o objeto-sombra novo nasce com sombra vazia.
  `QueryInterface` de IID fora do D3D9 (ex.: `IDirect3DDevice9Ex`) aborta com o GUID.

### Censo de imports (`re5 --census`)

| Data | Executável | Ligados | Com HLE |
|---|---|---:|---:|
| 2026-10-20 | `re5dx9.exe.unpacked.exe` (protegido: IAT do Enigma, não a real) | 21 | 4 |
| 2026-10-20 | `re5dx9.clean.exe` (despejo no OEP) | 270 | 136 (50,4%) |
| 2026-10-20 | `re5dx9.clean.exe` (Fase 4.1: user32/gdi32/SDL2) | 270 | 191 (70,7%) |
| 2026-10-20 | `re5dx9.clean.exe` (+ steam_api, d3d9 parcial) | 270 | 210 (77,8%) |
| 2026-10-20 | `re5dx9.clean.exe` (+ ponte COM do d3d9) | 270 | 211 (78,1%) |
| 2026-10-21 | `re5dx9.clean.exe` (+ entrada, rede, áudio/vídeo recusados, console, BSTR) | 270 | 241 (89,3%) |
| 2026-10-21 | `re5dx9.clean.exe` (+ sockets e gravação de AVI) | 270 | **270 (100%)** |

Faltando (270/270): nenhum. `re5 --census --missing` em 2026-10-21: `imports: 270 ligados, 270 implementados (100.0%), 0 faltando`.- **Serialização CPU↔GPU no Present (2026-11-22, NÃO TESTADO no aparelho).** O A54 apresentava em
  MAILBOX com 5 imagens e o `vkQueuePresentKHR` prendia a thread de render até a GPU acabar o quadro
  (quadro = CPU + GPU). Mudanças, todas com chave para voltar:
  - re5vk: present numa thread própria (`RE5VK_PRESENT_THREAD`, padrão 1 no Android; `=0` volta),
    um present pendente no máximo, fila Vulkan sob `qmu`; `thread_present_ms` no `RE5_FPS_LOG`.
  - re5vk no Android: FIFO com 3 imagens mesmo com o jogo pedindo "sem vsync" (`RE5VK_PRESENT=mailbox` volta).
  - `ANativeWindow_setFrameRate(60, FIXED_SOURCE)` para DXVK e re5vk (`RE5_FRAME_RATE=0` desliga, `=<n>` muda).
  - log da swapchain mostra também a transformação da tela (`da tela 0x..`), para decidir pré-rotação.
  - diagnóstico `RE5VK_SKIP_SMALL_PASSES=1` (imagem errada): não desenha alvos ≤ 1/16 do back buffer.
  - Não mudados, por já estarem certos no código: `RE5_QUERY_LAG` (a condição `>= lag` é a
    intencional; `lag 1` daria corrida com `Lock(NOOVERWRITE)`), máscara de núcleos grandes (já pega
    todos acima do menor cluster), ADPF (com quadro > 16,6 ms o relato pede mais clock, não menos).
  - DXVK 1.9.2b: `DXVK_RE5_PRESENT_QUEUE=1` + `DXVK_RE5_PRESENT_DEPTH=3` **juntos** nunca foram testados.
- **App Android: segundo plano, extração, tela cheia e caches (2026-11-22, A54).**
  - **Segundo plano FEITO** (A54, `work/android/a54_bg_*_20261122`): o jogo ia para o segundo plano e
    caía na volta, porque DXVK e re5vk guardavam o `ANativeWindow` da criação do device e o Android
    entrega outro. Agora o `SDLSurface` fecha um portão antes de a superfície morrer
    (`SDLActivity.nativeSurfaceGate`, `d3d9_host.c`): o Present espera, a saída de som pausa e o
    relógio do jogo (QPC/GetTickCount/timeGetTime, `re5_k32_clock_pause`) para. Na volta o re5vk
    recria superfície e swapchain (`re5_vkn_surface_recreate`) e a WSI da DXVK 1.9.2b pede a janela
    atual (`re5_dxvk_set_window_fn`). Medido: duas idas e voltas, mesmo processo, com vkmali e DXVK.
    A DXVK 2.6.2 não recebeu a WSI nova (não recompilada).
  - Extração: serviço em primeiro plano (`ExtractService`) e retomável (lista o .rar com `unrar lt`,
    apaga o que ficou pela metade, extrai com `-o-`). O `game.rar` com pasta `game/` é extraído direto
    no lugar; antes ia para `game/game/` e uma 2ª tentativa deixava uma cópia inteira (>16 GB), que
    agora é apagada. **Não testado no aparelho.**
  - Tela cheia imersiva no jogo (`SDLActivity.sForceImmersive`): barra de navegação oculta (medido).
  - Caches em `getCacheDir()` (`texcache`, `re5vk.pcache`, `dxvk`); os antigos de `files/` são apagados.
  - Configurações: "quadros em voo" sobe o `RE5_QUERY_LAG` junto (antes 3 virava 2 sem aviso);
    textos do modo paralelo e das threads de trabalho dizem o que fazem e o risco no ARM.
- **Carregamento no re5vk/Mali: recodificação ETC2 em paralelo (2026-11-22) — FEITO.** Medido no A54,
  qualidade toda HIGH, cache de texturas apagado antes de cada rodada (`work/android/a54_loadab_20261122`):
  do 1º Present ao fim do roteiro do benchmark 111 s com 6 auxiliares contra 174 s com
  `RE5VK_ETC2_THREADS=0`; do "Start" na tela de título até o menu responder, 39 s contra 100 s.
  O Mali não tem BC; o re5vk recodifica cada textura DXT para ETC2/EAC na CPU, numa thread só (a
  que dá o Unlock), com o resto da CPU ocioso; com texturas em qualidade alta são 4x os blocos e o
  carregamento fica muito mais lento (relato do usuário). `vk_etc2_pool.c` divide as linhas de
  blocos entre threads do host (`RE5VK_ETC2_THREADS`, padrão núcleos − 2, até 6; 0 = como antes);
  saída byte a byte igual (`tests/unit/test_etc2_pool.c`). Com o cache de texturas cheio (segunda
  abertura) a recodificação nem aparece no perfil: o ganho é na primeira abertura e depois de
  limpar o cache. Perfil do A54 (`work/android/a54_load_20261122`): com `RE5_FPS_LOG=1`, 24% da
  thread de render vai em `clock_gettime` da própria medição.
- **Clock da GPU no A54: GOS e ADPF novo descartados (2026-11-22, `work/android/gos_20261122`).** Benchmark,
  40 s cada, mesmas configurações: APK normal com a sessão ADPF nova (API 36: pipeline gráfico + janela,
  `setPreferPowerEfficiency(false)`, `notifyWorkloadIncrease` aceito) 17,5 fps, GPU 67% a 246 MHz; sem o
  ADPF novo (`RE5_PERF_GFX=0 RE5_PERF_BOOST=0`) 17,8 fps, 72% a 231 MHz; APK sem `appCategory`/`isGame`/
  `game_mode_config` 17,8 fps, 68% a 262 MHz. Nenhum muda o clock: não é trava do GOS por pacote de jogo
  nem falta de pedido ao PowerHAL. O ADPF novo fica (chaves para desligar). Já existia: buffers em
  memória host-visible coerente com troca no DISCARD (o "ring UMA" proposto não tira cópia nenhuma).
- **O compilador explica quase toda a queda de fps no A54 (2026-11-23).** O APK "antigo bom" que o usuário
  tinha (`apk7030/base.apk`) foi compilado com **clang 18.0.3 (NDK r27.2, o do Unity 6000.3.27f1)**, não com o
  NDK 30 (clang 21) que as builds recentes usam; também não era o commit `df54862a` (07/11), e sim o ramo
  `android` de ~10/11 (`49d13bf0`) com os arquivos de 07/11 que os commits de 10/11 perderam (6 sobrescritas do
  CRT em `config/overrides.txt`/`overrides.c`, `host_sync.h`, `thread.c`, `kernel32*.c`) e FFmpeg também em
  clang 18. Reproduzido com o NDK r27 (`libre5.so` 0,014% maior; todo o resto do APK idêntico byte a byte).
  Medido no A54 pelo usuário, DXVK: antigo reproduzido (clang 18) **33 fps**; código de 07/11 em clang 21 **24**;
  código atual em clang 21 **19**; **código atual em clang 18 30 fps**. Ou seja: NDK 30 custa ~10 fps, o código
  atual custa ~3. Padrão daqui em diante: compilar o Android com o NDK r27 (`ANDROID_NDK=<Unity>/NDK`) e o FFmpeg
  com o mesmo (`ANDROID_NDK_HOME`). O que ainda não separa os ~3 fps (30 vs 33): DXVK `192b` vs a antiga, Java.
  `-mtune=cortex-a78` não foi medido (APK `app-atual-a78.apk` existe, em clang 21).
  - **Correção de leitura (23/11, usuário):** os fps citados acima (33, 30, 24, 19) são o **pico no meio do
    benchmark, na mesma parte do teste**, não a média; e o vídeo do APK antigo de 17 dias atrás tem pico
    **32** (não 35). Na mesma parte, a build atual em clang 18 chegou a **29,1**. A diferença que resta é
    ~3 fps (29,1 vs 32); o D (código atual + Java antigo) chegou a 33 jogando. No benchmark automático
    (média de 90 s depois do roteiro, 1 rodada): C2 21,0 (p90 26,4), D 22,9 (p90 28,9); os picos de
    regime (30,6 e 30,6) são iguais, os "máximos" de 56-96 fps são telas de carregamento.
  - **Java do app custa fps (23/11, A54, 360p, mesma parte do benchmark, pico):** código atual com Java completo
    29,1; vídeo do APK antigo 32; atual com Java antigo (D) 33; **atual sem Java algum (`RE5_LEAN=1`, DXVK de
    referência) 35 (média 24,8)**. O Java atual custa ~6 fps de pico, o antigo ~4. `RE5_LEAN=1` no `re5_env.txt`
    pula controles na tela, monitor, tela de carregamento, leitor de log, vigia de controles e locks de Wi-Fi.
    Chaves separadas, para achar a peça que pesa: `RE5_NO_TOUCH=1`, `RE5_NO_HUD=1`, `RE5_NO_OVERLAY=1`,
    `RE5_NO_MISC=1`. DXVK padrão no Android passou a ser a de referência (`libdxvk_d3d9_ref.so`); a 192b é
    `RE5_DXVK=192b` (só ela tem o conserto da janela ao voltar do segundo plano).
- **DXVK padrão no Android volta a ser a 1.9.2b `192b` (2026-11-23).** Medida no A54, 360p, modo lean: `192b` e `ref` (a do APK
  de 07/11) empatam (pico 31, média ~25), então fica a que tem o conserto da janela ao voltar do segundo plano; `RE5_DXVK=ref`
  escolhe a antiga. APK `work/android/app-lean3.apk` (NDK r27, clang 18.0.3; não instalado). Ferramentas de medição salvas em
  `scripts/android_bench/`; prompts das próximas frentes em `docs/prompts/`.
- **Limpeza para o novo padrão (2026-11-23).** Estado anterior preservado no commit `5a0cfcdd`, tag `base-lean-2026-11-23`.
  Removidos da árvore: backends Vulkan nativos vkmali/vkadreno (`runtime/src/gfx/vk/`, `vkn/`, `re5vk.h`, `renderer.h`,
  `third_party/vk-bootstrap`, `third_party/VulkanMemoryAllocator`) e seus testes; a DXVK 2.6.2 portada (`android/dxvk_262`) e as
  DXVK `ref`/`old`; as telas/chaves do Vulkan nativo no app (renderizador, sincronia vertical, quadros em voo). `RE5_GFX` agora
  aceita só `dxvk` (padrão) e `gl` (externo); `vkmali`/`vkadreno`/`re5vk` abortam. Ficou `vk_loader.c` (driver Vulkan customizado
  da DXVK, em `runtime/src/gfx/`). **Padrão do Android:** DXVK 1.9.2b como `libdxvk_d3d9.so`, NDK r27 (clang 18), FFmpeg r27 em
  `build/ffmpeg-android`, `RE5_LEAN=1`. Docs do Vulkan nativo em `docs/arquivo/`. Build do PC e `ctest` verdes (33 de 34; `kernel32`
  é a intermitência de tempo que já existia: 15 de 15 execuções diretas passam, falha ~1 em 3 dentro do `ctest`); Android compila
  (`libre5.so` 76,9 MB) e empacota (`work/android/app-padrao.apk`); **não testado no aparelho**.

- **Varredura de CPU no A54, `app-cpu-2` (2026-11-23, `work/sweep_cpu2_20261123`, `scripts/android_bench/sweep_total.py`).** Primeira cena do
  benchmark, DXVK 192b, 360p, lean. Pico/média lidos no jogo pelo usuário: 31/25,9, 26/24,1, 31/24,7, 29,1/24,x (base: 35/26).
  Achados medidos: (1) nenhuma thread satura: `re5-main` 32% de CPU, render (`g00457C60`) 15%, `mali-cmar-backend` 20%; no perfetto a
  principal dorme 67% do tempo e a de render passa ~78% parada em `WaitForSingleObject` (0x00457C92, 20 sonos/s de 39 ms), esperando
  a principal; a principal espera 29% em 0x0042755B (327 sonos/s de 0,9 ms) e os 8 workers `g004278D0` ficam 6-11% prontos sem
  núcleo (8 workers + principal + render + dxvk-cs + driver em 4 núcleos grandes a ~1,7 GHz de 2,4). GPU: 58% de uso a 222 MHz.
  (2) `memmove` da principal (29% dela) NÃO é o `memcpy` do CRT (histograma `RE5_MEMCPY_PROF`: ~1,4 s em toda a sessão): é a cópia
  da sombra no `IDirect3DVertexBuffer9::Unlock` (73/s, 813 us, ~61 ms/s). (3) `@plt` 2,9% e `tlsdesc_resolver_dynamic` 1,4-4,5% por
  thread; `re5_guest_unlock_as` 14,9% da thread de render. (4) `Sleep` ~950 chamadas/s de 3,1 ms (Sleep(n) = n ms + 1 ms de tique).
  Sem ganho provado: `-Bsymbolic-functions` (`cpu-3`, 21,5 mil PLTs de `L_*` -> 0): pico 33, média 25,6, igual ao `cpu-2`.
  Ferramentas novas: `RE5_API_PROF` (tempo exato por thunk), `RE5_MEMCPY_PROF`, ranking de `Sleep` e cópias de Unlock no `RE5_FPS_LOG`,
  `sweep_total.py`, `ab_matrix.py` (A/B intercalado de chaves). Nada disto muda o fps por si; medir com `ab_matrix.py`.
  A/B intercalado no A54 (`ab_matrix.py`, 2 rodadas, 60 s, `work/ab_cpu4b_20261124`, `work/ab_cpu6_20261124`): base 24,3; `RE5_SLEEP_TICK_US=0` 24,7 e
  `RE5_WAIT_SPIN=0` 24,6 (dentro do ruído, espalhamento 0,4-0,6); `RE5_CPUS=4`/`6` 24,5/24,7 (1 rodada): **sem ganho**. Workers só nos núcleos pequenos
  (`RE5_WORKER_LITTLE=1`, experimento já removido): 23,8 contra 25,4 e **a tela piscou nos vídeos** (relato do usuário; decodificação na CPU): descartado.
  Unlock de buffers (`RE5_FPS_LOG`): VB 49/s, 4,9 MB médios (máx. 8 MB), 38 ms/s, na thread de render (que passa ~78% parada): fora do caminho crítico.
  Linhas de cache próprias para `g_hle_held`/`g_hle_waiting`/`g_holder` (`cpu-6`): base 25,4 contra 24,3 do `cpu-4`, 1 rodada válida: indício, não prova.

- **Backend Vulkan 1.1 nativo `vk2` (RE5_GFX=vk2), marco 1 (2026-11-24). PC FEITO; Android compila, NÃO testado no aparelho.**
  Módulo novo em `runtime/src/gfx/vk2/`; a DXVK segue o padrão (o `vk2` só liga com `RE5_GFX=vk2`, e a DXVK continua respondendo as
  consultas do adaptador, como no vkmali). **Novo, em C11 puro:** `vk2_ctx.c` (instância, escolha da GPU, device, swapchain, memória de
  GPU em blocos com sub-alocador próprio `vk2_freelist.h`, cache de `VkRenderPass`/`VkFramebuffer`) no lugar do C++ com vk-bootstrap + VMA
  (~3.300 linhas a menos de terceiros). Vulkan 1.1 puro: sem EDS, sem robustness2, sem dynamic rendering, sem importar memória do guest;
  estado de rasterização/profundidade/stencil e stride na chave do pipeline; no máximo 1 conjunto de descritores. **Recuperado da tag
  `base-lean-2026-11-23` (renomeado `vk2_*`, chaves `RE5VK2_*`):** tradutor SM3→SPIR-V (`vk2_dxso.c`), ETC2 em paralelo, cache de texturas,
  layouts por sub-recurso, oráculo TBDR, recursos D3D9 (`vk2_res.c`), device/envio/Present (`vk2_dev.c`) e desenho (`vk2_draw.c`), estes
  três já passados para o núcleo 1.0/1.1 (ramos de EDS apagados). **Ainda não reescrito do zero:** o núcleo de desenho (passes, descritores)
  é o do vkmali enxugado; os princípios 1 (StretchRect sem fechar passe), 3 (pré-aquecimento de pipelines) e 4 (conjunto de descritores
  persistente, UBO único) **não foram implementados**.
  - Evidência (PC, RTX 4050, MinGW, `build/host-tests`): `ctest -R "vk2|etc2|d3d9"` 11/11 verde (parser `RE5_GFX=vk2` em `test_d3d9`,
    DXSO ×3, layout, TBDR, ETC2, DXT→ETC2 e `vk2_freelist` novo). O jogo abre e renderiza o benchmark (capturas
    `work/vk2run/vk2_3000.png`, `vk2_5000.png`: personagens, texto e HUD certos) a 71–96 fps; ~51 passes e 1,0 envio por quadro; 
    `uploads_cb_sep` > 0 (os uploads de textura já saem do passe).
  - **Memória (garantida pela conta, medir no aparelho):** anéis por envio de 8 slots × (8 MB UBO + 32 MB staging) = 320 MB passaram a
    4 slots × (8 + 16) = 96 MB (`RE5VK2_UBO_MB`, `RE5VK2_STAGE_MB`); blocos de memória inteiramente livres voltam ao sistema (sobra um por
    tipo). Linha nova no `RE5_FPS_LOG`: `vk2 por quadro: passes, envios, draws/passe, pipelines, memória de GPU`.
  - **fps no A54: não medido.** A meta (superar 35/24,8 da DXVK, 360p) depende de teste no aparelho: `docs/PLANO_TESTE_VK2.md`.
  - **Pré-compilação de shaders/pipelines e botão de apagar cache (2026-11-24). PC FEITO; Android compila, não testado no aparelho.**
    `vk2_warm.c`: cada pipeline criado pelo jogo é gravado num manifesto (`vk2.shaders`: bytecode DXBC dos VS/PS, declaração de vértices e a
    chave de estado, com cabeçalho GPU/driver/versão da chave). No arranque seguinte 1–4 threads criam os pipelines antes do jogo pedir
    (`pipeline_create` passou a receber a declaração e a tabela de pipelines ganhou mutex; o shader é traduzido em objetos privados da
    thread). `RE5VK2_PRECOMPILE=1` (padrão, segundo plano) | `wait` (o 1º Present espera acabar, prazo `RE5VK2_PRECOMPILE_TIMEOUT`=180 s) | `0`;
    `RE5VK2_CACHE_CLEAR=1` apaga manifesto e `vk2.pcache`. **A primeira execução só aprende** (não há como saber os shaders sem o jogo
    pedi-los). Medido no PC: rodada 1 gravou 131 pipelines (63 VS, 65 PS, 339 KB); rodada 2 criou os 131 em 4 threads antes do jogo e a
    contagem de pipelines criados não subiu mais (131 estável nos logs seguintes).
    App: Configurações > Gráficos ganhou "Renderizador" (DXVK/vk2), "Compilar shaders (vk2)" (segundo plano / antes de entrar / desligado) e o
    botão "Apagar caches de shaders e texturas" (apaga `cache/vk2`, `dxvk`, `mesa` e diz quantos MB). O Java passa `RE5VK2_CACHE_DIR` e
    `RE5VK2_TEX_CACHE_DIR` (pasta de cache do app: "Limpar cache" do Android também apaga).
  - **Ligação VS→PS conferida.** O VS escreve e o PS lê pela mesma função `vk2_dxso_location(uso, índice)`; agora cada shader guarda a máscara de
    locations (`vk2_shader.locs`) e o `pipeline_create` avisa (`ligação VS->PS: o PS ... lê locations ... que o VS ... não escreve`) se o PS lê
    algo que o VS não escreve (valor indefinido). Nos 131 pipelines do benchmark no PC: nenhum aviso. Entradas do VS ligam por semântica da
    declaração (`decl_elem_of`), UBOs e samplers pelos mesmos bindings (`RE5VK2_BIND_*`) em todo shader.
  - **vk2 no A54: blit de apresentação em lote separado e passe sem dependência fragmento→vértice (2026-11-24). Medido pelo usuário: pico 45,5 / média 36.**
    Antes (vk2-1, mesmas condições, `bench_android.py` 100 s): média 29,3, mediana 22,9, p10 15,7; DXVK do `app-padrao`: 33,8 / 23,6 / 15,8.
    Achados nos logs do vk2-1: `gpu_ms` ≈ 1000 ms/s com 57% de uso no sysfs (o timestamp contava a espera), `thread_present_ms` ~900, `fence_ms` 250-320 nas
    cenas leves. Causa: o envio único esperava o semáforo de aquisição da swapchain em `COLOR_ATTACHMENT_OUTPUT`, então o 1º passe de cena esperava o compositor (vsync).
    Correção: o blit vai num 2º `VkSubmitInfo` do mesmo `vkQueueSubmit` (`RE5VK2_SPLIT_PRESENT`, padrão 1). Segunda mudança: a dependência de saída do `VkRenderPass`
    deixou de ter `VERTEX_SHADER` como destino (bolha fragmento→vértice da Mali, guia da Arm; `RE5VK2_RP_VS_DEP=1` volta). As duas entraram juntas em `app-vk2-2.apk`:
    **o ganho de cada uma isolada não foi medido.**
  - `RE5VK2_SUBMIT_EVERY=<n>` (envio a cada n passes): **piorou** (n=8: mediana 16,4, p10 12,2; 7,3 envios/quadro) e a 1ª versão travou o driver (envio no meio do `prepare`). Fica desligado.
  - PASS_TIMING (vk2-1, 360p): cena 640x360 450–580 ms/s com até 25 mil draws/s; sombra 1024x1024 85–130 ms/s com 1.300–4.300 draws/s; passes pequenos ~0,4–0,5 ms fixos.
  - **Base de 35 fps ≠ árvore de trabalho:** `app-base35-vk2.apk` (commit `b98db313` limpo + só o vk2; worktree `work/base35`) deu **fps menor** que `app-vk2-2.apk`:
    as edições de CPU sem commit (`thread.c`, `kernel32_sync.c`, `thunks.c`, `overrides.c`, `d3d9.c`) ajudam, e a DXVK da árvore atual (<33) é pior que a do `app-padrao`. Não medido com números.
  - Rastro de passes (PC, `RE5VK2_PASS_TRACE`): ~65% dos fechamentos são `SetRT:rt0->outro`; o jogo alterna alvos A↔B↔A (A com 1 draw, B com 16-19) e 16% dos passes reabrem o mesmo alvo.
    Passes de 0 draws são só ~3% em jogo. Próxima etapa estrutural: fila de passes com reordenação (estilo PPSSPP) para juntar as visitas ao mesmo alvo quando não há leitura cruzada.

## Toque nativo dentro do jogo (2026-11-24) — PC: testes verdes; Android: APK gerado, **não testado no aparelho**

- **Entrega ao jogo, decisão (evidência, não preferência).** Nesta sessão **não** foi feita engenharia reversa da estrutura de entrada do MT Framework
  no Ghidra; `docs/AUDITORIA_GHIDRA.md` não registra nada sobre o gerenciador de entrada. O que está medido no código do runtime: o jogo só lê
  teclado/mouse (`user32`/`dinput8`) e XInput (`xinput1_3.c`), e já funciona com o "controle de toque" somado ao usuário 0 (`re5_touch_merge`),
  com os ícones do controle e sem "conectado/desconectado" falso. Escrever direto na estrutura do jogo exigiria localizá-la e mantê-la entre
  builds, sem ganho de latência medido (a leitura do XInput é por chamada, sem fila). **Decisão: XInput como camada final** (permitido pelo
  critério do prompt) + cursor/clique do mouse nos menus (`re5_touch_pointer` → `user32`), que o RE5 já usa nos menus (o toque direto já funcionava assim).
  Se medirmos latência extra no aparelho, o próximo passo é achar o ponto de leitura no Ghidra.
- **O que foi feito.** `runtime/src/win32/touch_ui.c` (lógica, geometria, arquivo de layout), `touch_ui_draw.c` (desenho no `Present` pelo `IDirect3DDevice9`,
  para qualquer renderizador atrás da ponte; bloco de estado criado uma vez e só recapturado; vetor de vértices estático) e `re5/touch_ui.h`.
  Os eventos `SDL_FINGER*` são tratados no `user32` (`re5_touch_ui_event`) e `SDL_HINT_TOUCH_MOUSE_EVENTS=0` evita o mouse falso. Portado da
  `TouchControlsView`: multitoque por dedo, analógico flutuante, câmera por arrasto (sensibilidade, inverter Y), Correr/Mirar/Faca como interruptores,
  tiro rápido, recarregar, inventário, menus por toque direto ou por botões (VOLTAR/OK), esconder com controle físico e voltar no 1º toque,
  opacidade, escala, layout por controle. Vibração: 1 chamada JNI por toque a `GameActivity.vibrateTick()` (sem View).
- **Chaves.** Android: ligado por padrão; `RE5_TOUCH_JAVA=1` volta à `TouchControlsView` (só na transição), `RE5_NO_TOUCH=1` desliga os dois.
  PC: `RE5_TOUCH_NATIVE=1` (para testar com tela de toque). Configuração: o app grava `touch_layout.cfg` na pasta do jogo a cada abertura
  (`TouchConfig.java`, a partir das prefs `re5_layout` e `re5_settings`); `RE5_TOUCH_CFG` aponta outro arquivo. O editor continua no app.
- **Teste.** `tests/unit/test_touch_ui.c` (novo, no `ctest` como `touch_ui`): zonas e visibilidade, interruptores, tiro rápido e recarga com tempo,
  multitoque (andar + mirar + atirar), zona morta, câmera e inverter Y, menus (clique, arrasto, navegação, VOLTAR), inventário e troca de contexto,
  esconder com controle, arquivo de layout, geometria (limite de vértices). Resultado: `ok` (compilado com o mingw local no PC; o link do
  executável precisou de um shim de `clock_gettime64`/`nanosleep64` porque o `build/ffmpeg` local é de outro toolchain; é do ambiente, não do código).
  O `ctest` completo **não** foi rodado nesta sessão.
- **Limite.** O desenho é no back buffer do jogo (360p no A54): borda macia, mas não nítido como a resolução da tela. Nitidez total = desenhar depois do upscale em cada renderizador.
- **fps no A54: NÃO medido.** A meta (mesmo fps do lean, 35 de pico, com os controles visíveis) depende do usuário: `docs/PLANO_TESTE_TOQUE_NATIVO.md`.
- **Teste no PC (2026-11-24, `RE5_TOUCH_NATIVE=1`, DXVK 3.1.1, `RE5_GFX=dxvk`).** O `re5.exe` completo compilou e abriu o jogo com o toque nativo. Captura do menu principal
  (`RE5_D3D9_SHOT`): D-pad, TROCA, pausa e VOLTAR desenhados por cima do quadro, no mesmo `Present`. **Bug achado e corrigido:** o bloco de estado guardado entre quadros fazia o
  `IDirect3DDevice9::Reset` (800x600 na abertura) falhar com `D3DERR_INVALIDCALL` e o jogo morria com `ERR09`; agora o `d_Reset` chama `re5_touch_ui_device_release` antes. No PC o mouse
  vira um dedo (`SDL_HINT_MOUSE_TOUCH_EVENTS`). Com mouse em uso os botões somem (`hide_with_pad`); para ver, `hide_with_pad=0` num arquivo apontado por `RE5_TOUCH_CFG`.
  **Não testado em partida** (controles de gameplay, câmera, multitoque): só o menu foi capturado.

## Teto de 120 fps do próprio jogo removido (2026-11-25)
- **Causa:** o objeto de tempo do RE5 (ponteiro em 0x012340A4) guarda em `+0x3C` o teto de fps, gravado em
  0x00425F76 a partir da constante 120.0f (0x010BCDDC, compartilhada com outros usos). O laço de 0x00427039 espera
  `1000/teto` ms por quadro, mesmo com `VSYNC=OFF` e `FrameRate=VARIABLE`.
- **Mudança:** `game_fps_cap_lift()` em `runtime/src/win32/d3d9.c` troca o valor por 100000 no primeiro Present
  (só se ainda for 120.0f). `RE5_GAME_FPS_CAP=<fps>` escolhe o teto (120 = original). O `RE5_FPS_CAP` (limite do host/Android) é outro e não mudou.
- **Evidência:** PC, `RE5_GFX=dxvk RE5_FPS_LOG=1`: o menu passou de 120 fps (teto) para 320-385 fps; `ctest -R "d3d9|perf"` 4/4.
  Não medido no aparelho Android (lá o `RE5_FPS_CAP=60` do launcher continua valendo).

## Mods por pasta (ptbr-texto, ptbr-dublagem) e extração com porcentagem no launcher (2026-11-25) — código pronto; **não testado no aparelho nem no jogo**
- **Origem:** `bin_input/game com mods` é o jogo depois do instalador "Tradução e Dublagem do Resident Evil 5 Gold Edition"
  (sobrescreve os arquivos do inglês; os originais ficam em `Backup/`). O jogo continua em `Language=English`; o pacote só troca os dados.
- **Separação (sem tocar no jogo original):** `python3 scripts/build_ptbr_mods.py` compara com `bin_input/game` (MD5) e copia só o que muda
  para `work/mods/ptbr-texto` (47 arquivos, 798 MB: `.arc` de texto/imagens, `font00_j.tex`, 3 vídeos, 6 texturas) e
  `work/mods/ptbr-dublagem` (3147 arquivos, 371 MB: `sound/bgm/oto` e `sound/bgm_dc/oto`, 22 deles novos).
- **Runtime:** `re5_vfs_set_overlays` / `RE5_MODS=<pasta>;<pasta>` (vfs.c): arquivo comum que exista na pasta de mod vence o do jogo;
  diretórios e saves nunca. Os outros idiomas (`id/eng`, `id/spa`...) ficam intactos.
- **Launcher:** cada pasta de `<jogo>/mods/` (`ptbr-texto`, `ptbr-dublagem`, outras) aparece no card **Mods** pelo nome, com uma chave
  (`ModManager.java`; `mod.json` opcional com descrição/autores); as ligadas vão em `RE5_MODS` (`GameActivity`). O seletor de idioma voltou a ser só
  o da interface. Card "Agradecimentos" com os créditos.
- **Extração (launcher):** barra com porcentagem grande; tipo do arquivo pelos primeiros bytes (o seletor do Android dá nomes sem extensão e antes
  caía no ZIP); removido o atalho que extraía `Download/game.rar` no lugar do arquivo escolhido; checagem de espaço antes (cópia para o cache e extração);
  porcentagem também na cópia e no ZIP; erro do unrar com código explicado e as últimas linhas; cópia incompleta detectada; cache temporário apagado sempre.
- **Evidência:** teste de overlay (prioridade, caixa, diretório, saves, limpar) passou compilando `vfs.c` no modo POSIX no PC; `vfs.c` compila no modo
  Windows; `:app:compileDebugJavaWithJavac` ok. Extração e chaves **não** exercitadas no aparelho. `ctest -R vfs` só roda em Linux (o teste do vfs é `if(NOT WIN32)`); falta rodá-lo lá.
- **Créditos** (Central de Traduções: MJay, WannaNowProductions, TyAgO-ExTrEmE, Brtraducoes/RevolutionJTG, Rask, ElevenLabs; dublagem por IA) no README, nos `mod.json` e no launcher.
- **APK de teste:** `work/android/app-mods-1.apk` (NDK r27, `libre5.so` recompilada com o overlay). Pendente: copiar `work/mods/ptbr-*` para `<jogo>/mods/` no aparelho e conferir chaves, extração, texto, vozes e vídeos.

## Launcher de PC: jogo + mods entram, zip pronto sai (2026-11-26) — PC: construção medida; **celular: não testado**

> **Substituído em 04/12/2026** pelo desenho "só o código" (seção no fim deste arquivo): o zip único com jogo e mods
> deixou de existir; o que vale do que está abaixo é o SDK, a construção e a equivalência com o Python.

O jogador dá a pasta do jogo (`re5dx9.clean.exe` + `nativePC_MT`) e mods; o `scripts/pc_builder.py` (janela:
`scripts/pc_launcher.py`) devolve UM zip com o jogo, `mods/<nome>/` e `re5pack/{manifest.json,libre5.so}`. Só o código
traduzido é compilado no PC do jogador; o resto vem do SDK pré-compilado (`scripts/make_sdk.py`, 390 MB com o NDK r27).

| Item | Estado | Evidência |
|---|---|---|
| SDK Android arm64 | **FEITO** | `make_sdk.py` sobre `build/sdk-android` (runtime sem código gerado): 49 itens de link, clang 18.0.3 + lld; `pc_builder.py check` verde |
| Construção do jogo real com o SDK | **FEITO** (PC) | exe de referência, `--mod` de teste: catálogo 625 s (70.660) + 1464 sementes → 72.124; lift ~11 min, **0 falhas de lift**, 181 arquivos de janela + tabela de dispatch; compilação 182 `.o`; ligação 2 s: `libre5.so` 81,7 MB. Total ~30 min (16 núcleos, 6 jobs) |
| Equivalência com o caminho antigo | **FEITO** | `llvm-size`: `.text` 75,18 MB (novo) contra 74,53 MB (`build/android-arm64-ndk27`), `.data`/`.bss` iguais; 75.416 contra 75.413 símbolos exportados (3 funções a mais; o runtime mudou) |
| Zip | **FEITO** (com jogo de teste pequeno) | 98 MB: exe, `nativePC_MT`, `mods/`, `re5pack/`; sem compressão, zip64; manifesto com SHA-256 do exe e do `.so` |
| Limpeza | **FEITO** | temporários (877 MB de `.c`, objetos, catálogo) apagados; pasta do jogo intacta (testes + conferência) |
| Exe com SHA desconhecido | **FEITO** | aviso em vez de recusa; o portão é o `recon` (proteção). Testes `test_pc_builder.py` (24 testes verdes) |
| Prioridade dos mods | **código pronto** | manifesto `mods` (topo = vence); `ModManager.move` + ▲▼ no card; Java compila (`compileDebugJavaWithJavac`) |
| `PackManager` (extrai, confere SHA do exe pelo manifesto, copia o `.so` para `filesDir/native`, `GameActivity` o carrega) | **código pronto; não testado no aparelho** | Java compila; nada rodou no celular |

Achados: (1) o catálogo do zero **não** reproduz o do projeto sem `config/catalog_seeds.txt` (1.320 endereços; fora do git,
D7; vai só no SDK/release); (2) o `ld.lld.exe` precisa de `libxml2.dll` (o `pc_builder.py check` agora roda o lld);
(3) o FFmpeg de `build/ffmpeg` (Windows) é de outro MinGW e não liga com este gcc (`clock_gettime64`): o SDK Windows
(llvm-mingw, decidido) exige recompilá-lo. Não feitos: SDK Windows, `.exe` único com janela (PyInstaller), limpeza do
histórico do git (`b6c0da42`), o APK sem `libre5.so`, as strings novas em `i18n/*.json`.

### RE5Builder.exe (PyInstaller) e licenças (2026-11-26)

| Item | Estado | Evidência |
|---|---|---|
| `dist/RE5Builder/` (`RE5Builder.exe` janela + `re5-pipeline.exe` console + `sdk/`) | **FEITO**, 432 MB | `scripts/build_exe.py`; a janela abre (título conferido); a saída do tradutor chega em 2 s por pipe |
| Equivalência do `.exe` com o Python | **FEITO** | `lift` completo pelo `.exe` (633 s, 72.121 funções, 0 falhas, 1.471 `RECOMP_TODO`): **183 arquivos comparados, 0 diferentes** do lift em Python; `re5_0000.c` igual ao `generated/src` do projeto |
| Defeito achado e corrigido | **FEITO** | o lifter lê `tools/pcrecomp/runtime/recomp32_cpu/cpu.h`; sem ele desliga a análise de flags em silêncio (0 máscaras `_m(` no `.exe` contra 3527 só no `re5_0000.c`). Agora empacotado, e `check_sdk` o confere |
| `THIRD_PARTY_NOTICES.txt` + tela "Licenças" no app | código pronto | `scripts/gen_notices.py` (75 KB); Java compila; tela não vista no celular |
| `libhook_*.so` | origem confirmada | alvos do libadrenotools (BSD-2); nenhuma string do jogo |

Pendências: origem do binário `unrar` (assets/unrar, libunrar.so) e texto da licença dele; `LICENSE` na raiz (README diz MIT);
README mostra captura do benchmark com arte da Capcom; clique na janela e construção completa pelo `.exe` ainda não testadas.

## Comparação original x porte na mesma DXVK 2.6.2 (2026-11-26, PC i7-13620H + RTX 4050, 1280x720 janela, qualidade baixa, benchmark embutido, 120 s)
- Original (`re5dx9.exe`, DXVK 2.6.2 x86 oficial) 443,5 fps médio (p10 259, máx 954), 2,25 ms/quadro; porte (`re5.exe`, `RE5_GFX=dxvk RE5_DXVK=2.6.2`, lock do guest `hle`) 68,7 fps (p10 46, máx 136), 14,56 ms/quadro: **6,4x** em fps. PresentMon 2.6.0.
- CPU por quadro: original 316,9% de um núcleo / 443 fps = 7,2 ms de CPU somada; porte 197,1% / 68,7 fps = 28,7 ms (**4x mais CPU por quadro**, e menos paralelismo: 2,0 contra 3,2 núcleos). Thread principal do porte 83% de um núcleo (pico 101%); no original a maior thread usa 55% e quatro threads passam de 24%.
- GPU folgada nos dois (motor 3D ~15% nas amostras ativas), mas `MsGPUBusy` por quadro 5,9 ms no porte contra 1,1 ms no original: a cena pode não ser igual (não confirmado) ou o porte emite mais trabalho por quadro.
- Original: 251 mil trocas de contexto/s e kernel 89,5%; porte: 56 mil e 23%. Memória: porte 1,7 GB privados contra 0,76 GB.
- Limites: a cena não foi confirmada idêntica (as curvas de fps por 10 s diferem), uma rodada de cada. Scripts: `scripts/comparacao_rodada.ps1`, `scripts/comparacao_analisa_*.py`; dados em `work/comparacao_original_porte/rodadas/`.
- **Porte com vk2 (`RE5_GFX=vk2`, mesma rodada de 120 s, IMMEDIATE, RTX 4050):** 177,3 fps médio (p10 147, máx 465), 5,64 ms/quadro (p99 8,1), contra 68,7 do porte na DXVK 2.6.2 (**2,6x**) e 443,5 do original (**vk2 chega a 40% do original**). CPU somada 263% de um núcleo = 14,8 ms por quadro (DXVK do porte 28,7; original 7,2). `MsGPUBusy` por quadro 2,19 ms (DXVK do porte 5,88; original 1,12). Maior thread 60% (a do porte na DXVK era 83%). Resta ~2x de CPU por quadro contra o original.
- **Perfil do porte com vk2 no benchmark, PC (`RE5_PROFILE=20`, ~145 fps, 2026-11-26, `work/bench/prof_vk2_user/`):** das amostras com thread rodando, **código gerado do jogo 53-61%, handlers do host 28-31% (handlers D3D9/vk2 ≈ 23-28% do total: `DrawIndexedPrimitive` 8%, `DrawPrimitive` 3,4%, `SetTexture` 2,2%, `SetStreamSource` 1,7%), runtime/outros 10-15%, esperando o lock do HLE só 1-5%**. ~2 threads rodando por tick. Esperas por segundo: 31-62 mil sonos de `WaitForSingleObject` e ~1000 `Sleep` (~2,9 s dormidos/s); 137 mil contenções de CS por janela de 20 s, quase todas na CS de heap `0x337516B0` (SpinCount 4000, dona `g004278D0`) e na `0x2EDEF754` (SpinCount 0). `0x00F492A0` aparece com 9-18% das amostras mas é uma função de 2 instruções (`mov [..],imm; ret`): amostras de código gerado fora das funções mapeadas (artefato do mapeamento do perfil, já era 5,5% em 03/11); **não confirmei o que há ali**.
- **Correção (2026-11-26): as rodadas do porte acima usaram `build/host-tests` (CMake `Debug`: runtime em `-O0`, só o código gerado em `-O1`).** Refeitas com `build/host-rel` (`RelWithDebInfo`, runtime `-O2`), mesmo benchmark, 120 s, PresentMon: **porte vk2 231,3 fps (p10 170, 4,32 ms/quadro, p99 7,25)**, **porte DXVK 2.6.2 116,1 fps (p10 58, 8,61 ms/quadro, p99 20,8)**, original 443,5 fps (2,25 ms/quadro). Porte vk2 = 52% do original e 2,0x a DXVK; DXVK do porte = 26% do original. Contadores por thread dessas duas rodadas **não valem**: os CSV foram acrescentados aos das rodadas Debug (mesma pasta). O build de teste `host-tests` não deve ser usado para medir desempenho.
- **Perfil do porte com vk2 no build otimizado (`build/host-rel`, `RE5_PROFILE=20`, benchmark, ~165 fps com o perfil ligado; `work/bench/prof_vk2_rel/`):** amostras de threads rodando: **código gerado 66-72%, handlers do host 20-26% (D3D9: `DrawIndexedPrimitive` 8,3%, `SetTexture` 2,9%, `SetStreamSource` 2,9%, `DrawPrimitive` 2,7%, `Set*ShaderConstantF` 1,8%), runtime/outros 6%, esperando o lock do HLE 1,4-2%**; ~1,7 threads rodando por tick. Dentro do código gerado (98 mil amostras, por símbolo com `addr2line`): corpo das funções do jogo 60%, **acessos à memória do guest (`rd32`/`wr32`/`rdss`/`re5_ga_narrow`, já inlined) 29%**, helpers de x87/SSE ~7%. Por instrução do guest (`prof_lines.py`): 53% das amostras caem em linhas sem instrução x86 (prólogo/glue), 10% desvios, 10% SSE, 9% inteiro, 6,5% inteiro com memória, 5,7% call/dispatch. `0x00F492A0` (9,8%) continua sendo o balde de endereços além da última função gerada (artefato de `pf_find`).
- **Perfil dos handlers D3D9/vk2 por endereço (2026-11-26, `build/host-rel`, vk2, `RE5_PROFILE_HRIPS=<arquivo>` novo em `thread.c` + `scripts/prof_symbolize.py`; `work/bench/prof_vk2_h/`):** 16,6 mil amostras dentro de handlers. **32% eram a própria instrumentação do `RE5_FPS_LOG`** (`now_ns` 26,8%, `re5_stat_now_ns` 3,5%, `re5_stat_add_thread` 1,4%): com o log ligado a camada D3D9 parece ~1,5x mais cara do que é; **medir desempenho sem `RE5_FPS_LOG`** (PresentMon). Sem a instrumentação, os maiores: `prepare` 16,7%, busca de objeto COM pelo ponteiro do guest (`obj_of`+`read_slot`+`self_obj`+`refs_owner`+`handle_table.c`) ~21%, hashes (`fnv` da chave do pipeline, `set_cache_slot`, `pass_hash`) ~12%, `tex_is_depth` 4%, `vk2_img_needs_barrier` 3,8%.
- **Mudança (vk2_draw.c):** a chave do pipeline (~300 bytes) e a declaração de vértices passam a ser hasheadas por palavras de 64 bits (`hash_words`) em vez de FNV byte a byte. Só vale em memória. `ctest -R "vk2|d3d9"` 11/11. **Ganho de fps não medido** (esperado pequeno, ~2% da CPU dos handlers).
- **A/B das duas mudanças de CPU do vk2/D3D9 (2026-11-26, `build/host-rel`, vk2, 1280x720 baixa, benchmark do jogo, 90 s, média lida pelo usuário):** referência (`RE5_D9_TLCACHE=0 RE5VK2_FNV_HASH=1`) **259,9 fps**; nova (cache de objetos por thread em `obj_of` + hash por palavras da chave do pipeline) **262,2 fps** (+0,9%, uma rodada cada: dentro do ruído). As duas mudanças ficam ligadas por padrão e podem ser desligadas pelas chaves.
- **Código gerado em `-O2` contra `-O1` (2026-11-26, PC, GCC, vk2, benchmark do jogo, 90 s, média lida pelo usuário, uma rodada cada):** `-O1` 262,2 fps; **`-O2` 279,2 fps (+6,5%)**; o `re5.exe` ficou 2,4% menor (1,374 GB contra 1,408 GB). O A/B anterior de 259,9 contra 262,2 sugere ruído de ~1-2%. Log do `-O2`: sem erros além da trilha de saída do `ExitProcess`; 36.096 Present contra 35.675 da referência. **Só PC/GCC:** o Android usa clang 18 (NDK r27) e `RE5_GENERATED_OPT=-O1`; precisa de medida no A54 antes de mudar o padrão. Nota: nas rodadas do benchmark, o jogo faz `Reset` para 800x600 depois do título (visto nos logs do porte e da referência), qualquer que seja o `Resolution` do config; **não confirmei a resolução do benchmark do original**.

## Release PC release-pc-1 (2026-11-26): código gerado em -O2 vira o padrão
- Benchmark do jogo (vk2, PC, 90 s): **279,2 fps** com `-O2` contra 262,2 com `-O1` (+6,5%). `RE5_GENERATED_OPT` passa a `-O2` por padrão em `generated/CMakeLists.txt`; builds `host-rel` (-O1) e `windows-x64` apagados; `docs/RELEASE_PC.md` guarda como refazer. Android: APK `-O2` gerado para teste no A54 (**não medido**).

## Conquistas persistentes, aviso no jogo e tela no app (2026-12-04) — runtime: teste verde; Android: APK gerado, **não testado no aparelho**
- **Runtime (`steam_api.c`, ISteamUserStats011):** estatísticas e conquistas gravadas em `C:\Users\Player\SteamCloud\21690\conquistas.txt` (pelo VFS: `<jogo>/user/drive_c/Users/Player/SteamCloud/21690/`), lidas no primeiro acesso e regravadas inteiras (`.tmp` + `rename`) a cada `StoreStats`. Linhas `A <nome> <unix-hex>` e `S <nome> <valor-hex>`; linha inválida aborta (D8). `GetAchievement`, `GetAchievementAndUnlockTime` e `GetStat` devolvem o estado salvo; disco que falha volta `k_EResultFail` no `UserStatsStored_t`.
- **Lista de conquistas:** os nomes vêm da tabela do executável em `0x010CA1B8` (0x47 ponteiros, usada por `0x00714320`). A entrada 0 é o texto de preenchimento `"Nothing. GFWL starts counting at 1"`; **são 70 conquistas**, não 71. `GetNumAchievements` (#14, novo) devolve 70 e `GetAchievementName` (#15) o nome na ordem da tabela ("" fora da faixa). Tabela fora da imagem ou entrada sem `ACH_` aborta.
- **Aviso:** no Android, cada conquista nova chama `GameActivity.onAchievementUnlocked(String)` pelo JNI no `StoreStats`; o app mostra um aviso (troféu + "Conquista desbloqueada" + título) no canto inferior direito por 5 s, um de cada vez, numa View sobre o jogo (vale para DXVK e vk2). No PC só o log `conquista desbloqueada: ACH_...`.
- **App:** `AchievementsActivity` (X/70, barra, desbloqueadas com data primeiro, bloqueadas em cinza), cartão "Conquistas" no launcher, item no menu de configurações (vertical) e na lista lateral (horizontal). Títulos e descrições são nossos (`Achievements.java`), curtos; algumas descrições foram deduzidas do nome de API e podem não bater com a regra exata do jogo. Ícone `res/drawable/ic_trophy.xml` desenhado no projeto (âmbar/vermelho do launcher). Traduções en/es/zh/ru/ja em `scripts/android_i18n.py` (+116 chaves, só acrescentadas).
- **Evidência:** `ctest -R steam` 3/3 (`build/host-tests`, MinGW GCC): `test_steam_api` cobre leitura do arquivo de uma sessão anterior, `SetAchievement`+`StoreStats` gravando, `ClearAchievement` tirando, `GetStat` persistido, 70 nomes de uma tabela falsa em `0x010CA1B8` e a pilha do stdcall.
- **Não testado:** no aparelho (aviso, tela, JNI) e no jogo real (fim de capítulo desbloqueando de fato). O "Apagar os saves do jogo" do app apaga também as conquistas (mesma pasta).

## Launcher de PC: só o código vai no zip; o APK o pede (2026-12-04) — PC: construção medida; **celular: não testado**

Troca do "zip único com jogo e mods" por um zip pequeno com o que o APK não pode levar. O RE5Builder só pede o
`re5dx9.clean.exe` (ou a pasta que o tem) e devolve `RE5-codigo.zip`: `re5pack/libre5.so`, `re5pack/manifest.json` e o exe de que o
código veio. O jogo e os mods seguem pelos caminhos do app (game.rar/zip; Configurações > Mods com ▲▼ e backup). Base do APK:
branch `hibrido4`; trabalho na branch `claude/codigo-pack`.

| Item | Estado | Evidência |
|---|---|---|
| Construção real do modo "só o código" | **FEITO** (PC) | `pc_builder.py build --exe bin_input/re5dx9.clean.exe`: 23,6 min; 72.124 funções, **0 falhas de lift**, 1.587 `RECOMP_TODO`; 181 arquivos de janela; temporários apagados ao fim |
| Zip | **FEITO** | **34,5 MB**: `libre5.so` 81,7 → 28,6 MB, exe 16,3 → 5,9 MB (deflate); manifesto com `abi: 1`, SHA-256 do exe e do `.so` |
| Reprodutibilidade | **FEITO** | o `libre5.so` tem o mesmo SHA-256 (`fdd1ed91...`) e o mesmo tamanho (81.694.664 B) da construção de 26/11 |
| Card "Código do jogo" no launcher + `PackManager.describe` + ABI | código pronto | Java compila (`compileDebugJavaWithJavac`, branch sobre `hibrido4`); **não visto no aparelho** |
| ABI builder = app | **FEITO** | `PACK_ABI` (pc_builder.py) == `PackManager.ABI`: teste em `tests/python/test_pc_builder.py` (22 testes verdes) |
| Removido | **FEITO** | zip único (jogo + mods), escolha de pasta do jogo e de mods na janela, `--game-dir`/`--mod`, ordem dos mods no manifesto, `PackManager.summary` |
| `RE5Builder.exe` do desenho novo | **FEITO** | `dist/RE5Builder` na worktree: janela abre (título conferido), `re5-pipeline.exe` responde, `cpu.h` e `config/` dentro; clique na janela e construção por ele **não testados** |

Pendências: textos novos em `assets/i18n/*.json`; APK `hibrido4` com o card (não gerado); origem do binário `unrar`; `LICENSE` na raiz.

### Builder mais rápido e correções do app (2026-12-04)

| Item | Estado | Evidência |
|---|---|---|
| Lift em fatias (`run_lift.py lift --shard I/N`, `--merge N`) | **FEITO** | 4 processos: **116 s** + junção (118 s no total) contra ~10 min sequenciais; **183 arquivos comparados, 0 diferentes** da saída sequencial, estatísticas iguais; pico de memória por processo 144-219 MB |
| Regra de núcleos (`worker_count`/`pick_jobs`) | **FEITO** | quad = N-2, octa+ = N-1, limitado a 80% da RAM livre; 28 testes verdes. Compilação ainda sem medida de memória por processo (estimativa de 1000 MB) |
| Cache do catálogo por exe | código pronto | o catálogo (~10 min, 1 núcleo) é reaproveitado na 2ª geração; **não medido** |
| Travamento ao ligar mod / abrir o jogo | corrigido no código; **A54: não confirmado** | log do aparelho: 731 quadros pulados às 19:30 no launcher; causa: `ModInstaller.pending()` na thread de UI (plan com `resolveCase` listando pastas por arquivo). Agora assíncrono e com índice de pastas |
| Lentidão do launcher | corrigido no código; **A54: não confirmado** | `PackManager.describe` calculava SHA-256 do exe a cada `refresh()` (agora em segundo plano e memorizado); varredura de tamanho com freio; apagar saves/caches em segundo plano |
| 60 fps | opção religada; **A54: não confirmado** | log: vk2 pede "sem vsync" e cai em FIFO (Mali sem IMMEDIATE). Configurações > Gráficos: "Sincronia vertical (vk2)" e "Quadros em voo (vk2)" -> `RE5VK2_PRESENT`/`RE5VK2_LATENCY` |

## Release 0.2 e auditoria do que vai ao GitHub (2026-12-04)

Versão `0.2` (`versionCode 2`); APK `re5_port_0.2.apk` (15 MB) e `RE5Builder_0.2_windows-x64.zip` (141 MB) são anexos do release, nunca do git
(`release/` e `dist/` ficam no `.gitignore`).

| Verificação | Resultado | Como |
|---|---|---|
| Arquivos do jogo/derivados no histórico de `HEAD` e nas 4 branches do remoto | **nenhum** | nomes (`re5dx9`, `nativePC`, `libre5`, `.arc`, `.exe`, `bin_input/`, `generated/src/`, dumps, Steamless, `re5_logger`, `emu_unpack`, seeds) em todos os objetos alcançáveis |
| Executáveis por CONTEÚDO (MZ/PE, ELF) em blobs > 100 KB fora de `third_party/` | só `android/app/src/main/assets/unrar` (ELF, UnRAR; 0 strings do jogo) | `git cat-file --batch-check` + leitura dos 4 primeiros bytes de 53 blobs (HEAD) e 37 (remoto) |
| Binários rastreados (LFS) | `libdxvk_d3d9.so` (DXVK), 4 `libhook_*` (libadrenotools), `libunrar.so`: **0 strings** `re5dx9`/`capcom`/`resident evil`/`nativePC`/`mtframework` | `strings` |
| Código gerado pelo tradutor | **nenhum** | `RE5_COV(0x` só em `scripts/run_lift.py` (o modelo); `generated/` só tem README e o stub |
| Segredos (tokens, chaves, keystores, caminhos pessoais) | **nenhum** | `git grep` |
| Conteúdo dos anexos | **sem arquivo do jogo** | zip do RE5Builder: sem `nativePC`/`re5dx9`/`.arc`/`libre5`; APK: sem `libre5.so` nem exe |

Ressalvas que seguem abertas: origem/licença do binário `unrar`; `tools/nfsu2-reference` (projeto de terceiros, sem arquivo de licença próprio, com capturas de outro jogo);
listas de endereços do jogo em `config/*.txt` e nos docs (metadados, sem código); falta `LICENSE` na raiz (o README diz MIT); `catalog_seeds.txt` (endereços) vai dentro do SDK do RE5Builder.

## Suporte ao RecompLauncher (2026-12-05) — só Windows; **não testado dentro do RecompLauncher**

Seguindo `docs/ADD-SUPPORT.md` do elripalda/RecompLauncher. O RE5Builder entra como o programa que o launcher inicia: o jogador escolhe o
`re5dx9.clean.exe`, o launcher abre `RE5Builder.exe --game={input:game}` e o `RE5-codigo.zip` cai em `{data}/output`.

| Item | Estado | Evidência |
|---|---|---|
| `recomplauncher.json` na raiz e no topo do zip do release | **FEITO** | validado contra o schema oficial (`jsonschema`, 0 erros; os 3 exemplos oficiais também passam); `tests/python/test_recomplauncher_json.py` (9 testes) |
| `--game <exe ou pasta>` no RE5Builder | **FEITO** | janela abre com `--game=` e sem argumento; `game_arg` testado |
| Escrever só em `{install}`/`{data}` | **FEITO** | com `RECOMPLAUNCHER_DATA` o trabalho, o cache e o zip ficam em `{data}/work`, `{data}/cache`, `{data}/output`; 6 testes; antes iam para `%LOCALAPPDATA%` |
| Autoatualização | **não existe** | `grep` de rede/atualização nos scripts do pacote: vazio |
| Selo "Get it on RecompLauncher" | **FEITO** | README pt e en, apontando para recomplauncher.com (o projeto **não está no catálogo** `pc-catalog-web.json`) |
| Zip `RE5Builder_0.2_windows-x64.zip` com o JSON no topo | **FEITO** | `build_exe.py --zip 0.2`; SHA-256 nas notas do release |

Não testado: o fluxo dentro do RecompLauncher de verdade (Easy Setup, Play, o botão da pasta); caminhos de Linux e Mac (não há build); `dumps`/`check`
(não há CRC32 nem IDs verificáveis em Redump/No-Intro para esse executável, então ficaram de fora). Padrões da seção "Recomp Standards" ainda não atendidos:
sem build de jogo para PC (Windows/Linux/Mac), sem config legível em arquivo (o RE5Builder não tem configuração), sem Recomp Achievements.

## Gerar o código do jogo no celular (2026-12-07) — PC: caminho inteiro medido; **celular: não testado**

O card "Código do jogo" ganha "Gerar aqui no celular…": o jogador escolhe o `re5dx9.clean.exe` e o app traduz e
compila sem PC. O APK leva o tradutor e um compilador; o código do jogo continua nascendo no aparelho de quem tem
o jogo (D7). O texto do app explica o que é o `re5dx9.clean.exe` e diz que o app não remove a proteção nem indica como.

| Item | Estado | Evidência |
|---|---|---|
| Identidade pelo código, não pelo arquivo (`scripts/code_identity.py`) | **FEITO** | SHA-256 do `.text` (`0f0c2732…`, em `known_builds.json` como `code_sha256`) e hashes por página de 4 KB (2889 páginas, 58 KB). Clean de referência: 2889/2889 iguais; `re5dx9.exe.unpacked.exe` (Enigma): 0/2889. Despejo com ≥ 99% das páginas iguais usa as sementes do catálogo, menos as das páginas diferentes. `test_code_identity.py` (7 testes) |
| `pc_builder.translate()` + retomada | **FEITO** | catálogo/lift/compilação/ligação separados do zip; marcadores `catalogo.ok`/`lift.ok` e `.o` gravado como `.o.part` → `.o`. Rodada interrompida (PC desligado no meio) retomou pulando o que estava pronto |
| clang + lld 18.1.8 para aarch64-android | **FEITO** (compilado, **não executado em Android**) | `build_android_compiler.py host/llvm` com o NDK r27c no Windows: 2568 passos; depois do strip `libre5clang.so` 81 MB, `libre5lld.so` 43 MB, só libc/libm/libdl do sistema. Achado: com o NDK em caminho com espaço o CMake chama `CLANG_~1.EXE` e a ligação sai sem libc++; resolvido com `--driver-mode=g++` |
| Python 3.14.9 oficial para Android + capstone 5.0.7 | **FEITO** (montado, **não executado em Android**) | `libre5py.so` (lançador de 4 KB, `Py_BytesMain`, RUNPATH `$ORIGIN`), `libpython3.14.so` 6 MB, `libcapstone.so` 2 MB (só x86) |
| `builder_tools.zip` | **FEITO** | 36 MB: stdlib (18 MB), sysroot aarch64/API 29 (30 MB), headers e builtins/libunwind do clang, SDK do runtime (29 MB) com `code_pages.json`, scripts, `tools/pcrecomp` |
| `device_builder.py` de ponta a ponta (no PC, com o clang do NDK no lugar do do aparelho) | **FEITO** | catálogo + lift (4 processos) + compilação (6) + ligação → `re5pack/{manifest.json, libre5.so}` na pasta do jogo; compilação+ligação 3,0 min; `libre5.so` 85,7 MB, `.text` 65,1 MB, **75.416 símbolos exportados (igual ao builder do PC)**; manifesto `format 1, abi 1, origin celular`. Achado e corrigido: caminhos relativos faziam o compilador não achar o `stdlib.h` (teste novo) |
| App: `BuildService`, `BuilderTools`, `BuildProgress`, card e progresso | **código pronto** | `compileDebugJavaWithJavac` verde; `BuildProgressTest` 6/6; 38 frases novas em en/es/zh/ru/ja, nenhuma chave perdida |
| APK com o gerador | **montado, não instalado** | `assembleDebug`: 140 MB; leva `lib/arm64-v8a/libre5{py,clang,lld}.so`, `libpython3.14.so`, `libcapstone.so`, `assets/builder_tools.zip` |
| Python | **FEITO** | `unittest discover -s tests/python`: 159 testes, OK (1 pulado) |

Não testado / pendente: **nada disso rodou num celular** (o clang/lld/Python de Android nunca executaram; o atalho
`bin/ld.lld` → `libre5lld.so` por symlink e o `dlopen` dos módulos do Python em `filesDir` são as primeiras coisas a
conferir); tempo e memória no aparelho (sem medida; estimativa de 1–3 h); o SDK no zip é o de 26/11 (`build/sdk-out`),
anterior à release 0.2: para release, refazer o `make_sdk.py` a partir do runtime commitado; o APK de debug local
também leva `assets/re5dx9.clean.exe` e `libre5.so` de desenvolvimento (ignorados pelo git) e **não pode ser distribuído**.
Remontar as ferramentas: `python scripts/build_android_compiler.py all` (fontes em `work/toolchain-src/`).

## Extração: confere os dados do jogo, não o executável (2026-12-07) — JVM: testes verdes; **celular: não testado**

Jogadores mandavam o zip do jogo e recebiam "Arquivo incompleto… não encontrei nativePC_MT/ e re5dx9.exe" mesmo com o
jogo inteiro: o app exigia o executável junto dos dados, e uma pasta a mais por fora ("Resident Evil 5/nativePC_MT/…")
não era reconhecida (só uma pasta chamada `game/`).

| Item | Estado | Evidência |
|---|---|---|
| `GameCheck` (dados do jogo) | **FEITO** | confere em `nativePC_MT`, sem diferença de maiúsculas (como a VFS): `Image/Archive`, `sound`, `system`, `etc`, `effect`, `pawn`, `stage`, `id`, `system/shader.arc`, e ≥ 1100 `.arc` em `Image/Archive` (a instalação da Steam tem 1152; abaixo disso a mensagem fala em download cortado). Mensagens dizem o que falta; sem `nativePC_MT`, lista o que veio no arquivo. Pasta de referência (`bin_input/game`) atende a tudo |
| Arrumar o que veio | **FEITO** | pasta a mais por fora (até 3 níveis) sobe; conteúdo de `nativePC_MT` sem a pasta ganha a pasta; zip só do código (`re5pack/`) não é confundido com jogo incompleto. Vale para .zip e .rar |
| Executável fora da extração | **FEITO** | `isInstalled` = dados do jogo; o código (clean ou pacote) é conferido no card "Código do jogo" e ao jogar (antes, os dados: "Jogo incompleto" com a lista) |
| Testes | **FEITO** | `GameCheckTest` 9/9 (com `BuildProgressTest` 6 e `DriverPackageTest` 28: 43/43); `compileDebugJavaWithJavac` verde; 10 frases novas em en/es/zh/ru/ja, nenhuma chave perdida; Python 159 OK |

Espaço em disco: o build cruzado do LLVM (`work/toolchain-src/build-android`, 16 GB) foi apagado; o clang/lld sem
símbolos e os headers ficaram em `work/toolchain-src/android-bin/` (132 MB), de onde o `stage` remonta o APK sem
recompilar o LLVM.

## SDK atrasado no RE5Builder; vk2 com otimizações Mali/Adreno e 120 Hz (2026-12-09) — PC: testes verdes; **celular: não testado**

- **Causa do aborto `ISteamUserStats011::#15` no vk2 (fim de capítulo)**: a correção (f9ed7951, 04/12) nunca chegou ao celular.
  O SDK do RE5Builder (`build/sdk-out/android-arm64`, e o do zip da release 0.2) foi montado de `build/sdk-android`
  sem recompilar: `libre5_runtime.a` de 26/11 00:02, sem `GetAchievementName`, sem FSR, sem conquistas. Os 16 commits
  do runtime de 26/11 a 04/12 ficaram de fora de todo `RE5-codigo.zip` e da geração no celular (`builder_tools.zip`).
  Agora `make_sdk.py` roda `cmake --build <dir> -- -n` e **recusa** build atrasado (`--allow-stale` para forçar);
  `sdk.json` leva `commit`. Teste: `tests/python/test_make_sdk.py`. SDK, `builder_tools.zip` e APK refeitos hoje.
- Fora deste branch: só `hibrido4-cpu1` (2 commits: lock próprio do D3D9, ADPF com duração de GPU) — o SDK velho
  tinha parte disso; não foi juntado.
- vk2 (todas com chave para voltar):
  - DXT1 → ETC2 RGB8A1 (4 bpp, alpha de 1 bit) antes do RGBA8 (8 bpp); cache de texturas v6. Teste `dxt_to_etc2`:
    erro médio de cor 6,94, alpha errado 0.
  - `RE5VK2_RP_DEPS` padrão 0 no Android (dependências externas do passe tiradas; as barreiras por sub-recurso cobrem).
  - `RE5VK2_REBIND_VB` padrão só na ARM (vendorID 0x13B5); Adreno volta ao cache de vertex buffers.
  - Manifesto de shaders (`vk2.shaders`) mantido em driver novo da mesma GPU (antes recomeçava a aprender).
- App: "Taxa da tela" (máxima do aparelho / 60 Hz / sistema) → `RE5_FRAME_RATE` + `preferredRefreshRate` (120 Hz no A54).
- Investigação do pico de fps ao girar: `docs/INVESTIGACAO_ROTACAO_FPS.md` (reforço de clock do sistema, teto térmico).
- Vulkan 1.1 (vk2) é o **padrão do APK** (pref `gfx_renderer`: "" = vk2, "dxvk" = DXVK; "vk2" salvo vira ""); a UI
  diz só "Vulkan 1.1". Vsync com "Desligada" (`RE5VK2_PRESENT=off`: IMMEDIATE, senão MAILBOX, senão FIFO). O Android
  não expõe IMMEDIATE, então desligado = MAILBOX, com o present na thread própria. Ordem em `vk2_present_mode.h`,
  teste `vk2_present_mode`. "mailbox"/"immediate" salvos viram "off". **Não medido no A54** (risco: MAILBOX travava o
  quadro na Mali antes da thread de apresentação).
- Nome: "código do jogo" → **jogo decompilado** no app (6 idiomas), README (PT/EN), RE5Builder e LEIA-ME; zip
  `RE5-jogo-decompilado.zip` (o app aceita qualquer nome).

## CPU no Android: workers, chamadas sem TLS, código quente em ordem e PGO preparado (2026-12-24) — PC: testes verdes; **celular: não testado**

Detalhes, chaves e números em [`CPU_ANDROID.md`](CPU_ANDROID.md).

- **Lifter/`cpu.h` (vendorizado):** a `CPU` ganhou `host_thread` e `host_trail` no fim da estrutura (as posições antigas não
  mudam). O código traduzido é o mesmo, mas tem de ser recompilado junto com o runtime; pacote e SDK antigos não se misturam.
- Testes novos: `job_system_*` (o despachante de jobs do jogo refeito contra o `kernel32`, com estresse e vigia de travamento),
  `kernel32_sem_atalhos`, `test_pgo_android.py`. O `conferir_apk.py` passou a comparar todas as seções de código, não só a `.text`.
