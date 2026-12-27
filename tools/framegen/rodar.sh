#!/bin/sh
# tools/framegen/rodar.sh <pasta do NDK> <serial> <Lossless.dll do dono do aparelho>: custo da geração de quadros na GPU do celular, sem o jogo.
# A DLL e o binário vão para /data/local/tmp e saem no fim, dando certo ou não.
set -e
export MSYS_NO_PATHCONV=1
N="$1"; S="$2"; DLL="$3"; V=runtime/src/gfx/vk2; O="${TMPDIR:-/tmp}/fg_bench"; T=/data/local/tmp/re5_fg
[ -f "$DLL" ] || { echo "não achei a DLL: $DLL"; exit 1; }
mkdir -p "$O"; command -v cygpath >/dev/null && O=$(cygpath -m "$O")   # o clang do NDK é do Windows
CC=$(ls "$N"/toolchains/llvm/prebuilt/*/bin/clang* | grep -E '/clang(\.exe)?$' | head -1)
"$CC" --target=aarch64-linux-android29 -std=gnu11 -O2 -w -Iruntime/include -Ithird_party/dxvk-2.6.2/include/vulkan/include -Ithird_party/dxvk-native/include/native/windows \
    -Ithird_party/dxvk-native/include/native/directx tools/framegen/fg_bench.c $V/vk2_fg_graph.c $V/vk2_fg_dll.c $V/vk2_fg_dxbc.c -o "$O/fg_bench" -lvulkan -lm
[ "$S" = "so-compilar" ] && { echo "compilado: $O/fg_bench"; exit 0; }
trap 'adb -s "$S" shell "rm -rf $T" </dev/null' EXIT
adb -s "$S" shell "mkdir -p $T" </dev/null
adb -s "$S" push "$O/fg_bench" "$T/fg_bench" >/dev/null
adb -s "$S" push "$DLL" "$T/l.dll" >/dev/null
adb -s "$S" shell "chmod 755 $T/fg_bench" </dev/null
# largura altura fluxo desempenho gpu 16bits
for c in "640 360 0.75 1 0 1" "640 360 0.5 1 0 1" "640 360 0.75 1 0 0" "640 360 0.75 0 0 1" "1280 720 0.375 1 0 1" "1280 720 0.5 1 0 1"; do
    adb -s "$S" shell "$T/fg_bench $T/l.dll $c 120" </dev/null
done
