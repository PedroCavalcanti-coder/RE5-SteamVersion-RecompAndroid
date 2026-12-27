#!/system/bin/sh
# Grava no celular, a cada 4 s: CPU, espera na fila e núcleo de cada thread do jogo, clock por grupo de núcleos e, onde o
# aparelho deixa ler (Exynos), uso, clock e teto da GPU. Sem root, sem mudar nada no jogo, sem captura de tela.
# Uso: adb push scripts/nucleos_android.sh /data/local/tmp/
#      adb shell "setsid sh /data/local/tmp/nucleos_android.sh 1500 >/dev/null 2>&1 </dev/null &"
# Sai sozinho no fim do tempo, ou apagando /data/local/tmp/re5_nucleos.on. Leitura: scripts/nucleos_android.py.
N=${1:-1500}; ALVO=${2:-com.re5.recompiled:game}
D=/data/local/tmp; O=$D/re5_nucleos.txt; F=$D/re5_nucleos.on
G=/sys/kernel/gpu; C=/sys/devices/system/cpu/cpufreq
echo $$ > $F; : > $O
for p in $C/policy*; do echo "P ${p##*policy} $(cat $p/related_cpus | tr ' ' ',') $(cat $p/cpuinfo_max_freq)" >> $O; done
fim=$(($(date +%s) + N))
while [ "$(cat $F 2>/dev/null)" = "$$" ] && [ "$(date +%s)" -lt $fim ]; do
  J=$(pidof $ALVO)
  if [ -n "$J" ]; then
    {
      echo "T $(date +%s.%N) $(date +%H:%M:%S)"
      for p in $C/policy*; do echo "C ${p##*policy} $(cat $p/scaling_cur_freq 2>/dev/null) $(cat $p/scaling_max_freq 2>/dev/null)"; done
      [ -r $G/gpu_busy ] && echo "G $(cat $G/gpu_busy | tr -d ' %') $(cat $G/gpu_clock) $(cat $G/gpu_max_clock)"
      cd /proc/$J/task 2>/dev/null && { sed 's/^/S /' */stat; grep -H . */schedstat | sed 's/^/W /'; }
      cd /
    } >> $O 2>/dev/null
  fi
  sleep 4
done
[ "$(cat $F 2>/dev/null)" = "$$" ] && rm -f $F
