# Release do porte no PC (base de todas as próximas versões)

Esta é a versão de referência no PC. Só é trocada quando outra tiver desempenho **significativamente maior** no mesmo teste.
Toda mudança nova parte dela: mede-se contra ela (A/B no benchmark do jogo, mesma resolução e qualidade, sem `RE5_FPS_LOG`).

## release-pc-1 (2026-11-26)

- **Desempenho** (PC i7-13620H + RTX 4050, `RE5_GFX=vk2`, benchmark embutido do jogo, 90 s, média lida pelo usuário):
  **279,2 fps**. Mesmo código com o código gerado em `-O1`: 262,2 fps; referência sem as duas mudanças de CPU (abaixo): 259,9 fps.
- **O que a define** (em relação ao `2657eae6`):
  1. Código gerado compilado em **`-O2`** (`RE5_GENERATED_OPT`, agora o padrão de `generated/CMakeLists.txt`): +6,5%.
  2. Cache por thread dos objetos D3D9 do guest em `obj_of` (`RE5_D9_TLCACHE=0` desliga) e hash por palavras da chave do pipeline do vk2
     (`RE5VK2_FNV_HASH=1` volta ao antigo): juntos +0,9%, dentro do ruído, mantidos por não custarem nada.
  3. `RE5_PROFILE_HRIPS=<arquivo>` (perfil por endereço dentro dos handlers) e `scripts/prof_symbolize.py`.
- **Build:** `RelWithDebInfo` (runtime em `-O2`), nunca `Debug` para medir (o `Debug` deixa o runtime em `-O0` e distorce tudo). Pasta usada: `build/host-rel-o2`.

```bash
W="<pasta do mingw64 do WinLibs>/bin"
cmake -S . -B build/host-rel-o2 -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER="$W/gcc.exe" \
  -DCMAKE_CXX_COMPILER="$W/c++.exe" -DCMAKE_MAKE_PROGRAM="$W/ninja.exe" -DRE5_BUILD_TESTS=OFF \
  -DRE5_GENERATED_DIR=$PWD/generated/src -DRE5_GENERATED_OPT=-O2 -DRE5_MARCH=x86-64-v2 \
  -DRE5_DXVK_DIR=$PWD/build/dxvk -DRE5_FFMPEG_DIR=$PWD/build/ffmpeg-host -DRE5_GAME_DIR=$PWD/bin_input/game
cmake --build build/host-rel-o2 -j8
```

- **Builds que ficaram:** `build/host-rel-o2` (release) e `build/host-tests` (`Debug`, só para o `ctest`; não medir desempenho nele).
  Apagados: `build/host-rel` (`-O1`) e `build/windows-x64` (cache de outro usuário, não compilava aqui).
- **Teste A/B:** `scripts/comparacao_rodada.ps1` (administrador, PresentMon) e `scripts/comparacao_analisa_*.py`; `docs/prompts/05_comparacao_original_vs_porte.md`.
- **Android:** o clang do NDK r27 ainda usa `-O1` no release do aparelho (`docs/RELEASE_VK2.md` na branch `release/vk2-imediato-1`); o `-O2` no A54 está em teste.
