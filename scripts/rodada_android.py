#!/usr/bin/env python3
"""Grava uma rodada inteira do jogo no celular e compara trechos dela. O cabo só é preciso no começo e no fim.

    python scripts/rodada_android.py iniciar --serial <numero do adb devices>     (jogo FECHADO; depois o jogador roda o benchmark)
    python scripts/rodada_android.py ler     --serial <numero do adb devices> --saida pasta     (puxa tudo e devolve o re5_env.txt)
    python scripts/rodada_android.py tabela  pasta/jogo.log [--janela 5]

iniciar: guarda o re5_env.txt, liga RE5_FPS_LOG e RE5VK2_PASS_TIMING, e deixa no celular o logcat do jogo, o simpleperf
(entra quando o jogo abre) e o uso da GPU por segundo. A medição custa fps: vale a comparação entre trechos, não o número.
"""
import argparse
import os
import re
import subprocess
import sys

PKG = "com.re5.recompiled"
ENV = "/storage/emulated/0/Android/data/%s/files/game/re5_env.txt" % PKG
TMP = "/data/local/tmp/re5r"
KEYS = ["RE5_FPS_LOG=1", "RE5VK2_PASS_TIMING=1"]
MARK = "# rodada_android.py"

DEVICE = """#!/system/bin/sh
D=%(tmp)s; touch $D/on
logcat -c; logcat -v time -s RE5Native:V SDL:V -f $D/jogo.log & L=$!
( i=0; while [ -e $D/on ] && [ $i -lt %(secs)d ]; do read u < /sys/kernel/gpu/gpu_busy; read c < /sys/kernel/gpu/gpu_clock; read m < /sys/kernel/gpu/gpu_max_clock
  read b < /sys/devices/system/cpu/cpufreq/policy4/scaling_cur_freq; echo "$(date +%%H:%%M:%%S),${u%%%%%%*},$((c/1000)),$((m/1000)),$((b/1000))" | tr -d ' ' >> $D/gpu.csv; i=$((i+1)); sleep 1; done ) &
while [ -e $D/on ] && ! ps -A -o NAME | grep -q '%(pkg)s:game'; do sleep 1; done
date +%%H:%%M:%%S.%%N > $D/perf_inicio
/data/local/tmp/simpleperf record --app %(pkg)s -e cpu-clock -f 400 --call-graph fp --duration %(secs)d -o $D/perf.data > $D/perf.txt 2>&1 &
i=0; while [ -e $D/on ] && [ $i -lt %(secs)d ]; do i=$((i+1)); sleep 1; done
kill $L; rm -f $D/on
"""


def env_on(text):
    """re5_env.txt com as chaves da medição no fim (sem repetir)."""
    return env_off(text).rstrip("\n") + "\n" + "".join("%s\n%s\n" % (MARK, k) for k in KEYS)


def env_off(text):
    """Tira só o que a medição pôs."""
    out, skip = [], False
    for line in text.replace("\r\n", "\n").split("\n"):
        if skip:
            skip = False
            continue
        if line == MARK:
            skip = True
            continue
        out.append(line)
    return "\n".join(out)


FIELDS = [("fps", r"d3d9 +fps ([\d.]+)"), ("draws/s", r"draws (\d+) heap"), ("d3d9_ms", r"d3d9_ms ([\d.]+)"), ("present", r"d3d9_ms [\d.]+ present_ms ([\d.]+)"),
          ("lock_ms", r"lock_ms ([\d.]+)"), ("query", r"query (\d+) query_false"), ("q_falsa", r"query_false (\d+)"), ("gpu_ms", r"por s: quadros .* gpu_ms ([\d.]+)"),
          ("envios", r"envios ([\d.]+) gpu_ms"), ("fence", r"fence_ms ([\d.]+)"), ("em_voo", r"em_voo_ms ([\d.]+)"), ("passes", r"por s: quadros .* passes (\d+)"),
          ("entre_ms", r"entre passes ([\d.]+) ms")]


def table(lines, win):
    """[(hora, {campo: média})] por janela de `win` segundos do logcat -v time."""
    rx = [(n, re.compile(p)) for n, p in FIELDS]
    out, acc, t0, h0 = [], {}, None, ""
    for line in lines:
        m = re.match(r"\d\d-\d\d (\d\d):(\d\d):(\d\d)", line)
        if not m:
            continue
        t = int(m.group(1)) * 3600 + int(m.group(2)) * 60 + int(m.group(3))
        if t0 is None or t - t0 >= win or t < t0:
            if acc:
                out.append((h0, {k: sum(v) / len(v) for k, v in acc.items()}))
            acc, t0, h0 = {}, t, m.group(0)[6:]
        for n, r in rx:
            g = r.search(line)
            if g:
                acc.setdefault(n, []).append(float(g.group(1)))
    if acc:
        out.append((h0, {k: sum(v) / len(v) for k, v in acc.items()}))
    return out


def adb(serial, *args, data=None):
    env = dict(os.environ, MSYS_NO_PATHCONV="1")
    r = subprocess.run(["adb", "-s", serial, *args], input=data, stdin=None if data is not None else subprocess.DEVNULL, capture_output=True, env=env)
    return r.stdout.decode("utf-8", "replace")


def put_env(serial, text):
    adb(serial, "shell", "run-as %s sh -c 'cat > %s'" % (PKG, ENV), data=text.encode("utf-8"))
    if adb(serial, "exec-out", "run-as %s cat %s" % (PKG, ENV)) != text:
        sys.exit("o re5_env.txt não ficou como devia")


def start(serial, secs):
    if (PKG + ":game") in adb(serial, "shell", "ps -A -o NAME"):
        sys.exit("feche o jogo antes (as chaves são lidas ao abrir)")
    old = adb(serial, "exec-out", "run-as %s cat %s" % (PKG, ENV))
    if "No such file" in old:
        old = ""
    put_env(serial, env_on(old))
    adb(serial, "shell", "rm -f %s/on; sleep 1; rm -rf %s; mkdir -p %s" % (TMP, TMP, TMP))
    adb(serial, "shell", "cat > %s/run.sh" % TMP, data=(DEVICE % {"tmp": TMP, "pkg": PKG, "secs": secs}).encode())
    adb(serial, "shell", "setsid sh %s/run.sh >/dev/null 2>&1 &" % TMP)
    print("gravando por até %d s; %s" % (secs, adb(serial, "shell", "sleep 2; ls %s" % TMP).replace("\n", " ")))


def read(serial, out):
    os.makedirs(out, exist_ok=True)
    adb(serial, "shell", "rm -f %s/on; pkill -INT simpleperf; sleep 4" % TMP)
    put_env(serial, env_off(adb(serial, "exec-out", "run-as %s cat %s" % (PKG, ENV))))
    for f in ("jogo.log", "gpu.csv", "perf.data", "perf.txt", "perf_inicio"):
        adb(serial, "pull", "%s/%s" % (TMP, f), os.path.join(out, f))
    print("em %s: %s" % (out, ", ".join("%s %d KB" % (f, os.path.getsize(os.path.join(out, f)) >> 10) for f in sorted(os.listdir(out)))))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("acao", choices=["iniciar", "ler", "tabela"])
    ap.add_argument("log", nargs="?")
    ap.add_argument("--serial")
    ap.add_argument("--segundos", type=int, default=900)
    ap.add_argument("--saida", default="rodada")
    ap.add_argument("--janela", type=int, default=5)
    a = ap.parse_args()
    if a.acao == "iniciar":
        start(a.serial, a.segundos)
    elif a.acao == "ler":
        read(a.serial, a.saida)
    else:
        with open(a.log, encoding="utf-8", errors="replace") as f:
            rows = table(f, a.janela)
        print("hora    " + "".join("%9s" % n for n, _ in FIELDS))
        for h, d in rows:
            if d.get("fps"):
                print(h + "".join("%9.1f" % d[n] if n in d else "%9s" % "-" for n, _ in FIELDS))


if __name__ == "__main__":
    main()
