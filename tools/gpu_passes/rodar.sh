#!/bin/sh
# tools/gpu_passes/rodar.sh <pasta do NDK> <serial> [cadeias]: compila os shaders e o teste, e roda no aparelho.
set -e
export MSYS_NO_PATHCONV=1
N="$1"; H=windows-x86_64; D=tools/gpu_passes; O="${TMPDIR:-/tmp}/gpu_passes"; mkdir -p "$O"
for s in vert:fs.vert frag:down.frag comp:down.comp mip:../../runtime/src/gfx/vk2/shaders/mipgen.comp ref:mip_ref.frag; do n=${s%%:*}
  "$N/shader-tools/$H/glslc" -O -mfmt=c "$D/${s#*:}" -o "$O/$n.inc"; { echo "static const uint32_t k_$n[] ="; cat "$O/$n.inc"; echo ";"; } > "$O/$n.h"; done
"$N/toolchains/llvm/prebuilt/$H/bin/clang" --target=aarch64-linux-android29 -O2 -I"$O" "$D/gpu_passes.c" -o "$O/gpu_passes" -lvulkan
adb -s "$2" push "$O/gpu_passes" /data/local/tmp/re5_gpu_passes >/dev/null
adb -s "$2" shell "chmod 755 /data/local/tmp/re5_gpu_passes; /data/local/tmp/re5_gpu_passes ${3:-12}; rm /data/local/tmp/re5_gpu_passes" </dev/null
