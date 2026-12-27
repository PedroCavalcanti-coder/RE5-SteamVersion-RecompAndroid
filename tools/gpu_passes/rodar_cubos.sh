#!/bin/sh
# tools/gpu_passes/rodar_cubos.sh <pasta do NDK> <serial>
set -e
export MSYS_NO_PATHCONV=1
N="$1"; H=windows-x86_64; D=tools/gpu_passes; O="${TMPDIR:-/tmp}/gpu_passes"; mkdir -p "$O"
for s in cvert:cube.vert cref:cube_ref.frag ccomp:../../runtime/src/gfx/vk2/shaders/mipcube.comp; do n=${s%%:*}
  "$N/shader-tools/$H/glslc" -O -mfmt=c "$D/${s#*:}" -o "$O/$n.inc"; { echo "static const uint32_t k_$n[] ="; cat "$O/$n.inc"; echo ";"; } > "$O/$n.h"; done
"$N/toolchains/llvm/prebuilt/$H/bin/clang" --target=aarch64-linux-android29 -O2 -w -I"$O" "$D/gpu_cubes.c" -o "$O/gpu_cubes" -lvulkan
adb -s "$2" push "$O/gpu_cubes" /data/local/tmp/re5_gpu_cubes >/dev/null
adb -s "$2" shell "chmod 755 /data/local/tmp/re5_gpu_cubes; /data/local/tmp/re5_gpu_cubes; rm /data/local/tmp/re5_gpu_cubes" </dev/null
