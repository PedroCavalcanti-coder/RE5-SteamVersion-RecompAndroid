# Drivers Vulkan de terceiros (Turnip / Qualcomm) no Android

Branch `claude/drivers-gpu-59ddb0`. Escrito em 02/12/2026.

**Estado: implementado, compila e passa nos testes que não precisam de GPU; NÃO foi executado em
nenhum aparelho.** Nada aqui prova que um driver de verdade carrega no jogo: isso só o roteiro da
seção 8 mostra. **Correção de 02/12:** a primeira versão barrava o recurso fora de Adreno; o usuário
informou que o A54 (Exynos 1380, Mali-G68) aceita driver trocado (testado por ele num emulador de
Switch), e o gancho do AdrenoTools não depende do fabricante, então o bloqueio foi removido. Vale em
Adreno e em Mali; só o Modo Turbo continua exclusivo de Adreno (usa o kgsl).

## 1. O que o recurso faz

Em Configurações → Gráficos há a linha "Driver Vulkan customizado": o usuário importa um `.zip` no
formato AdrenoTools (Turnip/Qualcomm para Adreno, ou um driver feito para Mali), o app o valida e instala
na pasta privada, e na próxima partida o jogo abre o Vulkan por esse driver, tanto no vk2 quanto no DXVK.
Qualquer falha volta ao driver do sistema, com aviso e motivo. O app não baixa nada da internet.
O pacote tem de ser da família da GPU do aparelho: um driver de Adreno não serve em Mali e vice-versa
(o carregador não o confirma e cai no do sistema).

## 2. Auditoria: o que já existia e o que faltava

Já existia (commit `37337f06`) e continua valendo:

| Peça | Onde |
|---|---|
| Seletor de arquivo, lista, escolha e remoção | `SettingsActivity` (linha do driver, `ACTION_OPEN_DOCUMENT`) |
| Extração em `files/gpu_drivers/<id>/`, anti zip-slip, limites de 128 MB / 1024 entradas | `GpuDriverManager` |
| Os 4 ganchos do libadrenotools no APK, extraídos no `nativeLibraryDir` | `jniLibs/arm64-v8a/lib{hook_impl,main_hook,file_redirect_hook,gsl_alloc_hook}.so` + `useLegacyPackaging true` |
| `adrenotools_open_libvulkan` + `RE5VK_*` + DXVK recebendo o `vkGetInstanceProcAddr` | `runtime/src/gfx/vk_loader.c`, `d3d9_host.c`, `android/dxvk/android_wsi.cpp`; vk2 em `vk2_ctx.c`/`vk2_dev.c` |
| Modo Turbo GPU (Adreno) | `vk_loader.c` + `GameActivity` |

O que **faltava ou estava errado**:

1. **O log mentia.** O gancho do adrenotools (`hook_android_dlopen_ext`) cai em silêncio no driver do
   sistema quando não consegue abrir o customizado, e `adrenotools_open_libvulkan` devolve um libvulkan
   válido do mesmo jeito. O código antigo registrava "driver customizado carregado" sempre que o
   `dlsym` achava `vkGetInstanceProcAddr`, e passava esse `gipa` ao DXVK como se fosse o customizado.
   Não havia como saber se o driver foi mesmo usado.
2. **Validação rasa.** Só olhava `meta.json`, `libraryName` e `minApi`. Um `.so` x86, um ICD do Winlator
   ou um arquivo qualquer renomeado entravam, e só falhavam na partida.
3. **Gate "só Adreno" na tela, sem o mesmo critério no jogo, e baseado numa suposição errada.** Existia só na
   tela de Configurações. O A54 (Mali) aceita driver trocado, então o gate foi removido nos dois lugares.
4. **Driver que derruba o jogo derrubava sempre.** Sem proteção: se o driver causava SIGSEGV na partida,
   o app travava em toda abertura até o usuário lembrar de remover o driver.
5. **Sem retorno para o usuário.** Falha de carregamento só ia para o logcat.
6. **Detecção de GPU frágil** (`/dev/kgsl-3d0` e nome do SoC).
7. Sem testes de nada disso; textos novos sem tradução; `redirect` (file redirect do adrenotools) nunca
   era ligado.

## 3. Fluxo completo (como ficou)

```
Configurações → Gráficos → "Driver Vulkan customizado"            (Adreno e Mali)
  ├─ Importar .zip…  ACTION_OPEN_DOCUMENT → GpuDriverManager.importZip
  │      extrai em files/gpu_drivers/.importing_<t>/  (anti zip-slip, ≤128 MB, ≤1024 entradas)
  │      acha o meta.json (raiz ou até 2 pastas dentro; mais de um = ambíguo)
  │      valida (seção 4) → move para files/gpu_drivers/<id>/ → arquivos só de leitura
  │      seleciona o driver (gfx_driver_id)
  ├─ lista: "Sistema (padrão)" + drivers instalados (nome + driverVersion), um escolhido por vez
  ├─ Remover…  apaga a pasta; se era o escolhido volta ao sistema
  └─ Ajuda     texto de uso + GPU detectada (GpuInfo.describe())

GameActivity.onCreate → applyVulkanDriverEnv
  RE5VK_HOOK_DIR     = nativeLibraryDir        (onde o APK extraiu os 4 ganchos)
  RE5VK_DRIVER_PATH  = files/gpu_drivers/<id>/  RE5VK_DRIVER_LIB = libraryName
  RE5VK_DRIVER_TMP   = cache/adrenotools_tmp    (só API < 29 usa; mantido por compatibilidade)
  RE5VK_DRIVER_STATUS= files/gpu_driver_status.txt   (resposta do nativo)
  RE5VK_DRIVER_REDIRECT = <pasta do driver>/redirect  (só se o pacote tiver essa pasta)
  → beginLaunch (marca "partida com driver em andamento"); 25 s depois, ou ao sair, endLaunch

vk_loader.c  (1ª chamada de re5_vk_get_instance_proc_addr; vk2 e DXVK usam o mesmo gipa)
  grava state=loading → confere os 4 ganchos e o .so → adrenotools_open_libvulkan
  → instância Vulkan de teste (força o libvulkan a abrir o driver; confere GPU e API ≥ 1.1)
  → confere /proc/self/maps (o .so do pacote tem de estar mapeado)
  → state=custom (device, api)         ou        state=fallback + reason → driver do sistema
```

O jogo (`:game`) e as Configurações são processos diferentes; por isso o retorno e a proteção usam
**arquivos** em `files/`, não SharedPreferences.

## 4. Validação do pacote (`DriverPackage.java`)

Formato: ADPKG do libadrenotools (`third_party/libadrenotools/tools/ADPKG.md`): `meta.json` + o `.so`
principal + dependências com soname trocado. Regras aplicadas na importação **e** na listagem (um driver
que deixa de ser válido some da lista):

| Regra | Erro (código) |
|---|---|
| é um zip legível, ≤ 1024 entradas, ≤ 128 MB descompactado, sem caminho fora da pasta | `ZIP_*` |
| exatamente um `meta.json` (raiz ou até 2 níveis; `__MACOSX` ignorado), ≤ 1 MB, JSON válido | `META_*` |
| `schemaVersion` ausente ou 1 | `SCHEMA_UNSUPPORTED` |
| `libraryName` = `[A-Za-z0-9_.+-]+\.so`, sem pasta, sem ponto inicial | `LIB_NAME_INVALID` |
| `minApi` ≤ `Build.VERSION.SDK_INT` | `MIN_API` |
| o `.so` existe no pacote | `LIB_MISSING` |
| ELF de 64 bits, little-endian, `EM_AARCH64`, `ET_DYN` | `ELF_NOT_ELF` / `ELF_NOT_ARM64` / `ELF_NOT_SO` |
| a `.dynstr` tem o símbolo **`HMI`** (HAL_MODULE_INFO_SYM) | `ELF_NO_HMI` |

O `HMI` é a regra que mais pesa: quem abre o driver é o `hw_get_module` do Android e ele faz
`dlsym("HMI")`. Pacotes de ICD (Winlator, Linux, `vk_icdGetInstanceProcAddr`) não o têm, jamais
carregariam por este caminho, e agora são recusados já na importação com essa explicação.

**Versão da API Vulkan:** o `meta.json` não a declara (só `driverVersion`, texto livre), então não dá
para validar na importação. A verificação é na carga: a instância de teste exige `apiVersion ≥ 1.1`
(o jogo/vk2 precisam do 1.1) e recusa com `api_too_old`. O nome da GPU e a versão ficam no status.

`scripts/gpu_driver_check.py <pacote.zip> [--sdk N]` aplica as mesmas regras no PC, para conferir o
`.zip` antes de levá-lo ao celular.

## 5. Segurança e robustez

* **Adreno e Mali.** O hook do AdrenoTools redireciona o `dlopen` do HAL (`vulkan.<gpu>.so`) de qualquer
  fabricante, então não há bloqueio por família. `GpuInfo` (`ro.hardware.vulkan`, depois kgsl/mali0, depois
  SoC) só decide o Modo Turbo e o texto de diagnóstico ("GPU detectada" na Ajuda). Se o pacote não é da
  GPU do aparelho, o carregador não confirma o driver e cai no do sistema (`open_failed`, `probe_failed`
  ou `not_mapped`).
* **Fallback seguro.** Toda falha (ganchos ausentes, driver sumido, `open_failed`, instância de teste,
  API 1.0, driver não mapeado…) volta ao `libvulkan.so` do sistema, loga `RE5_WARN("vk", …)` com o
  motivo, grava `state=fallback` e a `GameActivity` mostra um aviso na tela. O jogo nunca fica sem
  Vulkan por causa do driver customizado.
* **Driver que derruba o jogo.** `GameActivity` grava `gpu_driver_pending.txt` ao começar com driver
  customizado e o apaga após 25 s de partida ou na saída normal. Se na próxima abertura o arquivo ainda
  existir, o jogo caiu (ou foi morto) nos primeiros segundos: o driver entra em `gpu_driver_blocked.txt`,
  o jogo abre com o do sistema e avisa. A linha nas Configurações mostra "(desativado)"; escolher o
  driver de novo na lista libera outra tentativa. Limite conhecido: fechar o app pelo recentes nos
  primeiros 25 s também conta como queda (falso positivo; basta escolher o driver de novo).
* **Arquivos do driver só de leitura** e dentro de `files/` (o Android 14+ recusa código gravável; o
  adrenotools exige que o `.so` não esteja em armazenamento compartilhado).
* **Nada é baixado.** Nenhuma chamada de rede foi adicionada: o pacote vem do arquivo que o usuário escolhe, e a procedência dele é decisão (e risco) do usuário.
* Nomes de pasta e de lib sanitizados; a pasta temporária `.importing_*` é sempre apagada.
* **Confirmação por mapa:** se a conferência de `/proc/self/maps` der falso negativo num aparelho real
  (aparece `not_mapped` mas o driver funciona), `RE5VK_DRIVER_TRUST=1` no `re5_env.txt` (Avançado) pula só
  essa conferência (a instância de teste continua). Falha segura: sem confirmação o jogo usa o sistema.

## 6. vk2 e DXVK

O vk2 (`vk2_ctx.c`, `vk2_dev.c`) não abre o libvulkan por conta própria: os dois pontos de entrada usam
`re5_vk_get_instance_proc_addr()`, então o driver escolhido já vale no vk2 sem mudança no renderizador.
Com `RE5_GFX=vk2` a DXVK ainda responde as consultas do adaptador e recebe o mesmo `gipa`, então as duas
veem o mesmo driver. Os dois pegam o `vkGetInstanceProcAddr` de `re5_vk_get_instance_proc_addr()`. DXVK: `d3d9_host.c` o
entrega por `dxvkAndroidSetInstanceProcAddr` só se `re5_vk_is_custom_driver()` (agora = confirmado, não
apenas "dlsym achou"); vk2: `vk2_ctx.c`/`vk2_dev.c` usam o mesmo ponteiro. `RE5_GFX` não muda nada aqui.
O driver vale para o processo todo (um driver só por partida).

## 7. O que foi testado nesta sessão (e como repetir)

| Teste | Resultado | Comando |
|---|---|---|
| `DriverPackage` (meta.json, ELF sintético **e** `.so` reais do NDK, zip-slip, limites, ambíguo, ICD, ids, status) — 28 casos | passou | `cd android && ./gradlew testDebugUnitTest` (JAVA_HOME = JBR do Android Studio) |
| `assembleDebug` com o Java novo | passou (APK de 15 MB com os 4 ganchos) | `cd android && ./gradlew assembleDebug` |
| `test_vk_loader` (parser de env, `path_tail`, conferência do maps, formato do status) | passou (compilado com gcc/MinGW) | `ctest --preset linux-debug -R vk_loader` (Linux) |
| `vk_loader.c` compila com `-DRE5_HAS_ADRENOTOOLS` para `aarch64-linux-android29` | passou (`-fsyntax-only`, NDK r27) | clang do NDK |
| contrato Java↔nativo (variáveis `RE5VK_*`, códigos de motivo, ganchos no APK, `useLegacyPackaging`, traduções) | passou | `python -m unittest tests/python/test_gpu_driver_contract.py` |
| `scripts/gpu_driver_check.py` | passou | `python -m unittest tests/python/test_gpu_driver_check.py` |

**NÃO deu para testar (exige aparelho Adreno):**

* se um Turnip/Qualcomm de verdade carrega, cria o device e roda o jogo (DXVK e vk2);
* se `getprop ro.hardware.vulkan` e `GpuInfo.describe()` detectam certo (agora só afetam o Turbo e o
  diagnóstico);
* se o driver de Mali do usuário passa na regra do `HMI` (vem do `hw_get_module`, que vale para qualquer
  HAL de Vulkan; se um pacote legítimo for recusado, dizer qual é o `.so`);
* a instância Vulkan de teste antes do DXVK/vk2 criarem a deles (deve ser inofensiva; não medida);
* a conferência de `/proc/self/maps` com o caminho que o linker do Android realmente mostra
  (supõe que o `.so` aparece como `…/gpu_drivers/<id>/<lib>`; ver `RE5VK_DRIVER_TRUST`);
* o custo/benefício de FPS de qualquer driver;
* os avisos na tela (Toast) e a proteção contra queda num crash real;
* Android 14/15 com SELinux estrito carregando `.so` de `files/` (é o caminho que o adrenotools
  documenta e que outros emuladores usam, mas não foi exercitado aqui);
* as telas em si (Configurações) em qualquer aparelho: só foi compilado.

O build do `libre5.so` com o `vk_loader.c` novo (CMake Android/NDK) também não foi refeito aqui: o
`.so` não está no repositório. Falta gerar o APK completo antes do teste no aparelho.

## 8. Roteiro de teste num aparelho Adreno

Pré-requisito: APK completo (com o `libre5.so` novo). Um pacote de driver: um `.zip` de Turnip no
formato AdrenoTools (por exemplo, os lançamentos do repositório *K11MCH1/AdrenoToolsDrivers* — conferir
a procedência você mesmo; não verifiquei nesta sessão). Antes, no PC:
`python3 scripts/gpu_driver_check.py turnip.zip` (deve dizer `OK`).

1. **Detecção.** Configurações → Gráficos: deve aparecer "Driver Vulkan customizado" (e, só em Adreno,
   o "Modo Turbo GPU"). Ajuda → "GPU detectada: Adreno|Mali (ro.hardware.vulkan=…, …)".
2. **Importar.** Importar .zip → escolher o pacote → toast "Driver instalado: …" e a linha mostra o
   nome. Repita com um `.zip` qualquer e com um pacote de ICD: devem dar a mensagem de erro (seção 4).
3. **Jogar** (renderizador DXVK, depois vk2). Ao voltar às Configurações a linha de baixo deve dizer
   "Última partida: driver customizado em uso — Turnip Adreno (TM) 7xx (Vulkan 1.3.x)". O nome da GPU
   com "Turnip" prova que não foi o driver do sistema.
   Conferência por fora: `adb logcat -s hook_impl re5 | grep -i -E "custom|driver"` (o gancho loga
   `loading custom driver: …`; ou `falling back!` se falhou) e
   `adb shell run-as com.re5.recompiled cat files/gpu_driver_status.txt` (APK debug).
4. **Falha provocada.** Com o driver escolhido: `adb shell run-as com.re5.recompiled rm files/gpu_drivers/<id>/<lib>`
   → ao jogar, a lista já não mostra o driver (validação da listagem) e o jogo abre no sistema com o
   aviso. Outro teste: um Turnip de outra geração de GPU; deve cair com `open_failed`/`probe_failed`
   e aviso, ou, se derrubar o processo, na abertura seguinte aparecer "(desativado)" e o aviso de queda.
5. **Remover** o driver e jogar: volta ao sistema sem aviso, `gpu_driver_status.txt` sem entrada nova.
6. **A54 (Mali-G68):** mesmo roteiro com um driver feito para Mali (o do emulador de Switch que você já
   usou, se vier em `.zip` AdrenoTools com `meta.json`; senão `scripts/gpu_driver_check.py` diz o que
   falta). Se o status der `not_mapped` mas o driver parecer em uso, tente `RE5VK_DRIVER_TRUST=1` no
   `re5_env.txt`. Teste nos dois renderizadores: `RE5_GFX=vk2` (o de mais FPS) e o DXVK.

Se algo disso falhar, o `gpu_driver_status.txt` e a linha `vk:` do log dizem em qual etapa.

## 9. Arquivos tocados

`runtime/src/gfx/vk_loader.c`, `runtime/include/re5/vk_loader.h`, `tests/unit/test_vk_loader.c`,
`android/app/src/main/java/com/re5/recompiled/{DriverPackage,GpuDriverManager,GpuInfo,GameActivity,SettingsActivity}.java`
(só `applyVulkanDriverEnv` + ciclo de vida no GameActivity; só a linha do driver no SettingsActivity),
`android/app/build.gradle` (dependências de teste), `android/app/src/test/…/DriverPackageTest.java`,
`scripts/android_i18n.py` + `assets/i18n/*.json` (40 textos novos em en/es/zh/ru/ja),
`scripts/gpu_driver_check.py`, `tests/python/test_gpu_driver_{check,contract}.py`.
