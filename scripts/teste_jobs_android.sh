#!/bin/sh
# Job system no aparelho, sem abrir o jogo: estresse (nenhum sinal perdido) e µs por lote do jeito antigo e do novo de
# acordar os workers, intercalados, mais os ns por chamada de import. ~1 minuto. Aparelho parado e frio.
#   ninja -C build/android test_job_system
#   scripts/teste_jobs_android.sh build/android/test_job_system <serial> [segundos de estresse por rodada] [rodadas]
# O runtime manda stdout e stderr para o logcat no Android: o resultado é lido de lá, pelo pid.
set -e
export MSYS_NO_PATHCONV=1
D=/data/local/tmp/re5_jobs
adb -s "$2" push "$1" $D >/dev/null
adb -s "$2" shell "chmod 755 $D; r=0; while [ \$r -lt ${4:-3} ]; do r=\$((r+1)); for m in '0 0 0' '2 1 1'; do set -- \$m
RE5_GUEST_LOCK=hle RE5_JOB_WAKE=\$1 RE5_CPU_LOCAL=\$2 RE5_THUNK_FAST=\$3 $D ${3:-3} >/dev/null 2>&1 & P=\$!; wait \$P
echo \"== RE5_JOB_WAKE=\$1 RE5_CPU_LOCAL=\$2 RE5_THUNK_FAST=\$3 rodada \$r saida=\$?\"
logcat -d --pid=\$P -s RE5Native:V | grep -E 'us/lote|ns/chamada|TRAVOU|estresse|falhou' | cut -c60-; done; done; rm $D" </dev/null
