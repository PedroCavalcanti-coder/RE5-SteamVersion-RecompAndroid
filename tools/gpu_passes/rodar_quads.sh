#!/bin/sh
# tools/gpu_passes/rodar_quads.sh <pasta do NDK> <serial>: luminancia, texturas de efeito e reflexo, passe x compute, no aparelho.
# <serial> = pc: compila com gcc e roda na GPU do PC (confere imagem; o tempo so vale no aparelho).
set -e
export MSYS_NO_PATHCONV=1
N="$1"; H=windows-x86_64; D=tools/gpu_passes; O="${OUT:-${TMPDIR:-/tmp}/gpu_quads}"; Q=runtime/src/gfx/vk2/shaders/quad.comp; G="$N/shader-tools/$H/glslc"; mkdir -p "$O"
"$G" -O -mfmt=c "$D/quad_ref.vert" -o "$O/qvert.inc"; "$G" -O -mfmt=c -DREF_FRAG -fshader-stage=fragment "$Q" -o "$O/qfrag.inc"; "$G" -O -mfmt=c "$Q" -o "$O/qcomp.inc"
for n in qvert qfrag qcomp; do { echo "static const uint32_t k_$n[] ="; cat "$O/$n.inc"; echo ";"; } > "$O/$n.h"; done
if [ "$2" = pc ]; then gcc -O2 -I"$O" -Ithird_party/dxvk-2.6.2/include/vulkan/include "$D/gpu_quads.c" -o "$O/gpu_quads.exe" "$SYSTEMROOT/System32/vulkan-1.dll" && "$O/gpu_quads.exe"; exit; fi
"$N/toolchains/llvm/prebuilt/$H/bin/clang" --target=aarch64-linux-android29 -O2 -I"$O" "$D/gpu_quads.c" -o "$O/gpu_quads" -lvulkan -lm
adb -s "$2" push "$O/gpu_quads" /data/local/tmp/re5_gpu_quads >/dev/null
adb -s "$2" shell "chmod 755 /data/local/tmp/re5_gpu_quads; /data/local/tmp/re5_gpu_quads; rm /data/local/tmp/re5_gpu_quads" </dev/null
