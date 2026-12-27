#!/bin/sh
# Compila tests/unit/test_shadow_pages.c com o NDK e roda no aparelho: scripts/teste_unlock_a54.sh <clang do NDK> <serial>
set -e
export MSYS_NO_PATHCONV=1
OUT="${TMPDIR:-${TEMP:-/tmp}}/re5_pages"
"$1" --target=aarch64-linux-android29 -O2 -Iruntime/include tests/unit/test_shadow_pages.c -o "$OUT"
adb -s "$2" push "$OUT" /data/local/tmp/re5_pages >/dev/null
adb -s "$2" shell "chmod 755 /data/local/tmp/re5_pages; /data/local/tmp/re5_pages; r=\$?; rm /data/local/tmp/re5_pages; exit \$r" </dev/null
