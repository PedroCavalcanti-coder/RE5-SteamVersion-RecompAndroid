#!/usr/bin/env python3
"""Varredura completa de desempenho do RE5 no A54, sem root (2026-11-23).

Roda o benchmark roteirizado ate a primeira cena e, nela, mede o maximo que o celular deixa em passes
separados (cada um reabre o jogo; instrumentos que custam CPU nao contaminam os outros):

  fps    RE5_FPS_LOG so: fps por segundo (pico/media/p10), Present, d3d9_ms, present_ms, lock_ms, query; sysfs da
         GPU e das CPUs a 2 Hz (clock, uso, temperatura), schedstat por thread (CPU, ESPERA NA FILA, trocas de
         contexto), latencia por quadro do SurfaceFlinger (desejado/apresentado/pronto). Referencia da base
         (commit inicial): pico 35, media 26.
  api    + RE5_API_PROF (tempo exato por thunk: cada metodo D3D9, cada Wait*, Sleep, arquivo...) e
         RE5_MEMCPY_PROF (quem chama o memcpy/memmove do CRT). Custa fps: o relatorio mostra quanto.
  cpu    sem instrumento no jogo: simpleperf record por funcao/thread/chamador (relatorio no PC, simbolos do
         libre5.so sem strip) e simpleperf stat com contadores de hardware (ciclos, IPC, cache, desvios) se o
         kernel deixar.
  trace  perfetto de 10 s: estado de cada thread (executando / na fila / dormindo / disco), frequencia por nucleo,
         frequencia da GPU, FrameTimeline do SurfaceFlinger. Analise no PC se `pip install perfetto`.

Uso: sweep_total.py <pasta_saida> [--passes fps,api,cpu,trace] [--secs 60] [--full] [--unstripped libre5.so]
                     [--dwarf] [CHAVE=VALOR ...]
--full liga o Java do app (sem RE5_LEAN=1). CHAVE=VALOR vai para o re5_env.txt de todos os passes.
O re5_env.txt do aparelho e restaurado no fim, mesmo com erro. O celular precisa estar livre e autorizado.
Gera <pasta>/RELATORIO.md com tudo junto e guarda os dados crus ao lado.
"""
import argparse
import csv
import glob
import io
import os
import re
import statistics as st
import subprocess
import sys
import threading
import time

ADB = os.environ.get("ADB", r"C:\Users\Dev_RV01\AppData\Local\Android\Sdk\platform-tools\adb.exe")
NDK = os.environ.get("RE5_NDK", r"C:/Program Files/Unity/Hub/Editor/6000.3.27f1/Editor/Data/PlaybackEngines/AndroidPlayer/NDK")
PKG = "com.re5.recompiled"
GAME_DIR = f"/storage/emulated/0/Android/data/{PKG}/files/game"
SCRIPT = "300:Return,+500:Down,+250:Down,+250:Return,+300:Return"
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
BASE_PEAK, BASE_MEAN = 35.0, 26.0   # commit inicial, mesma cena
GPU_DIRS = ["/sys/kernel/gpu", "/sys/class/misc/mali0/device", "/sys/class/devfreq/*mali*", "/sys/devices/platform/*mali*",
            "/sys/devices/platform/*.mali"]
NL = "\n"


# --------------------------------------------------------------------------------------------- adb
def adb(*a, inp=None, timeout=180):
    return subprocess.run([ADB] + list(a), input=inp, capture_output=True, text=True, errors="replace", timeout=timeout)


def sh(cmd, timeout=180):
    return adb("shell", cmd, timeout=timeout).stdout


# ---------------------------------------------------------------------------------- parsers (testados)
def parse_fps_log(text):
    """Linhas `RE5_FPS_LOG` depois da ultima tecla do roteiro -> lista de dicts por segundo (sem os 5 primeiros s)."""
    lines = text.splitlines()
    i0 = max((i for i, l in enumerate(lines) if "RE5_INPUT_SCRIPT: Present" in l), default=0)
    rows = []
    for l in lines[i0:]:
        m = re.search(r"fps ([\d.]+) \(Present \d+\).*?draws (\d+).*?lock_ms ([\d.]+) d3d9_ms ([\d.]+) present_ms ([\d.]+)"
                      r"(?: query (\d+) query_false (\d+))?", l)
        if m:
            rows.append({"fps": float(m[1]), "draws": int(m[2]), "lock_ms": float(m[3]), "d3d9_ms": float(m[4]),
                         "present_ms": float(m[5]), "query": int(m[6] or 0), "query_false": int(m[7] or 0)})
    return rows[5:]


def fps_summary(rows):
    f = [r["fps"] for r in rows]
    if not f:
        return None
    s = sorted(f)
    return {"n": len(f), "pico": max(f), "media": st.mean(f), "mediana": st.median(f), "p10": s[len(s) // 10],
            "p90": s[min(len(s) - 1, len(s) * 9 // 10)],
            "draws_quadro": sum(r["draws"] for r in rows) / max(sum(f), 1),
            "d3d9_ms": st.mean(r["d3d9_ms"] for r in rows), "present_ms": st.mean(r["present_ms"] for r in rows),
            "lock_ms": st.mean(r["lock_ms"] for r in rows)}


def parse_apiprof(text):
    """Ultimo relatorio RE5_API_PROF do logcat: [(nome, ms_s, chamadas_s, us_chamada)] -- media dos relatorios."""
    acc = {}
    for m in re.finditer(r"apiprof\s+(\S+)\s+ms/s\s+([\d.]+)\s+chamadas/s\s+([\d.]+)\s+us/chamada\s+([\d.]+)", text):
        acc.setdefault(m[1], []).append((float(m[2]), float(m[3]), float(m[4])))
    out = []
    for n, v in acc.items():
        out.append((n, st.mean(x[0] for x in v), st.mean(x[1] for x in v), st.mean(x[2] for x in v)))
    return sorted(out, key=lambda r: -r[1])


def parse_memcpyprof(text):
    """memcpyprof: ultimo valor acumulado por endereco de retorno -> [(ret, chamadas, bytes, medio, max, ms)]."""
    last = {}
    for m in re.finditer(r"memcpyprof.*?ret=0x([0-9A-F]+) chamadas=(\d+) bytes=(\d+) medio=(\d+) max=(\d+) ms=([\d.]+)", text):
        last[m[1]] = (m[1], int(m[2]), int(m[3]), int(m[4]), int(m[5]), float(m[6]))
    return sorted(last.values(), key=lambda r: -r[5])


def parse_thread_snapshot(text):
    """Saida do laco 'T tid|comm|run_ns wait_ns slices|vol nonvol|utime stime|cpu' -> {tid: dict}."""
    out = {}
    for l in text.splitlines():
        if not l.startswith("T|"):
            continue
        p = l.split("|")
        if len(p) < 6:
            continue
        sched = p[3].split()
        ctx = re.findall(r"(\d+)", p[4])
        us = p[5].split()
        try:
            out[int(p[1])] = {"comm": p[2].strip(), "run_ns": int(sched[0]), "wait_ns": int(sched[1]),
                              "slices": int(sched[2]), "vol": int(ctx[0]) if ctx else 0,
                              "invol": int(ctx[1]) if len(ctx) > 1 else 0, "utime": int(us[0]), "stime": int(us[1]),
                              "cpu": int(us[2]) if len(us) > 2 else -1}
        except (ValueError, IndexError):
            continue
    return out


def thread_deltas(a, b, secs):
    """Diferenca de duas fotos: [(comm, tid, cpu_%, fila_%, trocas/s, invol/s, cpu_ult)] por CPU usada."""
    rows = []
    for tid, y in b.items():
        x = a.get(tid)
        if not x or x["comm"] != y["comm"]:
            continue
        run = (y["run_ns"] - x["run_ns"]) / 1e9
        wait = (y["wait_ns"] - x["wait_ns"]) / 1e9
        rows.append((y["comm"], tid, 100.0 * run / secs, 100.0 * wait / secs, (y["vol"] - x["vol"] + y["invol"] - x["invol"]) / secs,
                     (y["invol"] - x["invol"]) / secs, y["cpu"]))
    return sorted(rows, key=lambda r: -r[2])


def parse_sf_latency(text):
    """`dumpsys SurfaceFlinger --latency`: (periodo_ns, [(desejado, apresentado, pronto)]) sem as linhas vazias."""
    ls = text.split()
    if not ls:
        return 0, []
    period = int(ls[0]) if ls[0].isdigit() else 0
    rows = []
    for i in range(1, len(ls) - 2, 3):
        try:
            d, p, r = int(ls[i]), int(ls[i + 1]), int(ls[i + 2])
        except ValueError:
            continue
        if p <= 0 or p > 1 << 62 or d > 1 << 62:   # 0 e INT64_MAX = quadro ainda nao apresentado
            continue
        rows.append((d, p, r))
    return period, rows


def sf_layer_names(text):
    """Nomes de camada do `--list` (com e sem o sufixo #id) que sao do jogo, SurfaceView primeiro."""
    out = []
    for l in text.splitlines():
        m = re.search(r"RequestedLayerState\{(.+?) parentId", l)
        n = (m[1] if m else l).strip()
        if "re5" in n.lower() or "SurfaceView" in n:
            for c in (n, re.sub(r"#\d+$", "", n)):
                if c not in out:
                    out.append(c)
    out.sort(key=lambda n: ("re5" not in n.lower(), "Background" in n, "BLAST" not in n))
    return out


def sf_summary(frames):
    """Intervalos entre apresentacoes e latencia pronto->apresentado."""
    fr = sorted(set(frames), key=lambda t: t[1])
    if len(fr) < 10:
        return None
    iv = [(fr[i + 1][1] - fr[i][1]) / 1e6 for i in range(len(fr) - 1)]
    s = sorted(iv)
    q = lambda p: s[min(len(s) - 1, int(len(s) * p))]
    lat = sorted((p - r) / 1e6 for _, p, r in fr if r > 0 and p >= r)
    per_sec = {}
    for _, p, _ in fr:
        per_sec[p // 1_000_000_000] = per_sec.get(p // 1_000_000_000, 0) + 1
    f = list(per_sec.values())[1:-1] or list(per_sec.values())
    return {"quadros": len(fr), "fps_media": st.mean(f), "fps_pico": max(f), "iv_p50": q(0.5), "iv_p95": q(0.95), "iv_p99": q(0.99),
            "iv_max": s[-1], "acima_50ms": sum(1 for x in iv if x > 50), "acima_33ms": sum(1 for x in iv if x > 33.4),
            "pronto_para_tela_p50": lat[len(lat) // 2] if lat else 0, "pronto_para_tela_p95": lat[int(len(lat) * 0.95)] if lat else 0}


def parse_samples(text):
    """Linhas `S|uptime|caminho=valor|...` -> {caminho: [valores numericos]}; valores nao numericos sao ignorados."""
    series = {}
    for l in text.splitlines():
        if not l.startswith("S|"):
            continue
        for kv in l.split("|")[2:]:
            k, _, v = kv.partition("=")
            m = re.match(r"\s*(-?\d+(?:\.\d+)?)", v)
            if m and k:
                series.setdefault(k, []).append(float(m[1]))
    return series


def bucket(dso, sym):
    """Classe do simbolo do simpleperf: para dizer ONDE o tempo vai, nao so qual funcao."""
    d, s = dso.lower(), sym
    if "kernel" in d or d.startswith("[") or s.startswith("[kernel"):
        return "kernel (futex/syscall/escalonador)"
    if "dxvk" in d:
        return "DXVK (front-end D3D9)"
    if "vulkan" in d or "mali" in d or "gralloc" in d or "egl" in d:
        return "driver Vulkan/Mali"
    if "libc.so" in d or d.endswith("libm.so"):
        return "libc (memmove/memcpy/malloc...)"
    if "libre5" in d:
        if re.match(r"^(L_|g?[0-9A-Fa-f]{8}|re5_ov_|func_)", s):
            return "codigo gerado do jogo (guest)"
        if s.startswith("re5_") or s.startswith("k_") or "thunk" in s:
            return "runtime/HLE (re5_*)"
        return "libre5 outros"
    if "libsdl" in d or "libavcodec" in d or "libavutil" in d:
        return "SDL/FFmpeg"
    return "outros (" + os.path.basename(dso) + ")"


def parse_report_csv(text):
    """CSV do `simpleperf report --csv`: lista de dicts (cabecalho achado pelo nome das colunas)."""
    rows = list(csv.reader(io.StringIO(text)))
    for i, r in enumerate(rows):
        if r and r[0].strip() == "Overhead":
            hdr = [c.strip() for c in r]
            return [dict(zip(hdr, x)) for x in rows[i + 1:] if len(x) >= len(hdr)]
    return []


def pct(x):
    try:
        return float(str(x).strip().rstrip("%"))
    except ValueError:
        return 0.0


# --------------------------------------------------------------------------------------------- coleta
class Sweep:
    def __init__(self, a):
        self.a = a
        self.out = a.out
        os.makedirs(self.out, exist_ok=True)
        self.md = []
        self.old_env = None
        self.pid = ""

    def note(self, s=""):
        print(s, flush=True)
        self.md.append(s)

    # -- ciclo do jogo
    def launch(self, tag, env):
        d = os.path.join(self.out, tag)
        os.makedirs(d, exist_ok=True)
        adb("shell", f"am force-stop {PKG}")
        time.sleep(2)
        adb("shell", f"run-as {PKG} rm -f files/game_running files/game_launch_claimed")
        adb("shell", f"cat > {GAME_DIR}/re5_env.txt", inp=NL.join(env) + NL)
        adb("logcat", "-c")
        log = os.path.join(d, "logcat.txt")
        lc = subprocess.Popen([ADB, "logcat", "-v", "threadtime"], stdout=open(log, "wb"), stderr=subprocess.DEVNULL)
        adb("shell", "input keyevent KEYCODE_WAKEUP")
        t0 = time.time()
        adb("shell", f"am start -n {PKG}/.GameActivity --es GAME_DIR {GAME_DIR} --es LAUNCH_ID sweep-{int(t0 * 1000)}")
        ok = False
        while time.time() - t0 < 420:
            time.sleep(2)
            text = open(log, encoding="utf-8", errors="replace").read()
            m = re.search(r"RE5_INPUT_SCRIPT: (\d+) teclas", text)
            n = int(m[1]) if m else None
            if n and len(re.findall(r"RE5_INPUT_SCRIPT: Present", text)) >= n:
                ok = True
                break
            if "Fatal signal" in text:
                break
        time.sleep(3)
        pids = {p: sh(f"pidof {p}").strip() for p in (f"{PKG}:game", PKG)}
        self.pid = (pids[f"{PKG}:game"] or pids[PKG]).split()[0] if (pids[f"{PKG}:game"] or pids[PKG]) else ""
        return d, log, lc, ok

    def stop(self, lc):
        adb("shell", f"am force-stop {PKG}")
        time.sleep(1)
        lc.terminate()

    # -- coletores
    def probe_sysfs(self, d):
        """Lista (e guarda) os arquivos numericos legiveis da GPU; devolve os caminhos para amostrar."""
        cmd = ("for dir in " + " ".join(GPU_DIRS) + "; do for f in $dir/*; do [ -f $f ] && v=$(head -c 80 $f 2>/dev/null) "
               "&& [ -n \"$v\" ] && echo \"$f=$(echo $v | tr '\\n' ' ')\"; done; done")
        text = sh(cmd)
        open(os.path.join(d, "sysfs_gpu_probe.txt"), "w", encoding="utf-8").write(text)
        paths = [l.split("=", 1)[0] for l in text.splitlines() if "=" in l and re.match(r"-?\d", l.split("=", 1)[1].strip())]
        for c in range(8):
            paths.append(f"/sys/devices/system/cpu/cpu{c}/cpufreq/scaling_cur_freq")
        thermal = sh("ls -d /sys/class/thermal/thermal_zone*/temp").split()
        return paths + thermal[:24]

    def sampler(self, d, paths, secs, box):
        loop = ("i=0; while [ $i -lt %d ]; do printf 'S|%%s' \"$(cut -d' ' -f1 /proc/uptime)\"; " % int(secs * 2)
                + "for f in " + " ".join(paths) + "; do printf '|%s=%s' $f \"$(head -c 24 $f 2>/dev/null | tr -d '\\n ')\"; done; "
                "echo; sleep 0.5; i=$((i+1)); done")
        box["samples"] = sh(loop, timeout=secs + 90)
        open(os.path.join(d, "sysfs_samples.txt"), "w").write(box["samples"])

    def thread_snapshot(self):
        if not self.pid:
            return {}
        cmd = (f"for t in /proc/{self.pid}/task/*; do s=$(cat $t/stat 2>/dev/null); s=${{s##*) }}; set -- $s; "
               "echo \"T|${t##*/}|$(cat $t/comm)|$(cat $t/schedstat 2>/dev/null)|$(grep ctxt $t/status | tr '\\n' ' ')"
               "|${12} ${13} ${37}\"; done")
        return parse_thread_snapshot(sh(cmd))

    def sf_poller(self, secs, box):
        names = sf_layer_names(sh("dumpsys SurfaceFlinger --list"))
        box["sf_layer"] = None
        frames = []
        for n in names:   # o 1o nome que devolve quadros
            if len(parse_sf_latency(sh(f"dumpsys SurfaceFlinger --latency '{n}'"))[1]) > 5:
                box["sf_layer"] = n
                break
        if box["sf_layer"]:
            t_end = time.time() + secs
            while time.time() < t_end:
                frames.extend(parse_sf_latency(sh(f"dumpsys SurfaceFlinger --latency '{box['sf_layer']}'"))[1])
                time.sleep(1.5)
        box["sf_frames"] = frames

    # -- passes
    def window(self, d, secs, extra_threads=()):
        """Coleta de fundo comum a todos os passes durante `secs` segundos."""
        box = {}
        paths = self.probe_sysfs(d)
        ths = [threading.Thread(target=self.sampler, args=(d, paths, secs, box)),
               threading.Thread(target=self.sf_poller, args=(secs, box))] + [threading.Thread(target=f) for f in extra_threads]
        a = self.thread_snapshot()
        t0 = time.time()
        for t in ths:
            t.start()
        for t in ths:
            t.join()
        b = self.thread_snapshot()
        el = time.time() - t0
        open(os.path.join(d, "threads.txt"), "w", encoding="utf-8").write(
            NL.join(f"{r[0]}\t{r[1]}\tcpu%={r[2]:.1f}\tfila%={r[3]:.1f}\ttrocas/s={r[4]:.0f}\tinvol/s={r[5]:.0f}\tcpu={r[6]}"
                    for r in thread_deltas(a, b, el)))
        box["threads"] = thread_deltas(a, b, el)
        box["series"] = parse_samples(box.get("samples", ""))
        return box

    def report_common(self, box):
        n = self.note
        th = box.get("threads", [])
        n("\n**CPU por thread** (schedstat: `cpu%` = tempo executando, `fila%` = pronto mas sem nucleo livre, `invol/s` = preempcoes)\n")
        n("| thread | tid | cpu% | fila% | trocas/s | invol/s | ultimo nucleo |\n|---|---|---|---|---|---|---|")
        for r in th[:14]:
            n(f"| {r[0]} | {r[1]} | {r[2]:.1f} | {r[3]:.1f} | {r[4]:.0f} | {r[5]:.0f} | {r[6]} |")
        ser = box.get("series", {})
        gp = [(k, v) for k, v in ser.items() if k.startswith(("/sys/kernel/gpu", "/sys/class/misc", "/sys/class/devfreq", "/sys/devices/platform"))]
        if gp:
            n("\n**GPU (sysfs, 2 Hz)**\n\n| no | media | min | max |\n|---|---|---|---|")
            for k, v in gp:
                n(f"| `{k}` | {st.mean(v):.1f} | {min(v):.0f} | {max(v):.0f} |")
        cf = [(k, v) for k, v in ser.items() if "scaling_cur_freq" in k]
        if cf:
            n("\n**Clock por nucleo (MHz medio / max)**: " + ", ".join(
                f"cpu{re.search(r'cpu(\d+)', k)[1]} {st.mean(v) / 1000:.0f}/{max(v) / 1000:.0f}" for k, v in cf))
        tz = [(k, v) for k, v in ser.items() if "thermal_zone" in k]
        if tz:
            hot = sorted(((max(v), k) for k, v in tz), reverse=True)[:3]
            n("\n**Temperatura maxima**: " + ", ".join(f"{x:.0f} ({k.split('/')[-2]})" for x, k in hot))
        sf = sf_summary(box.get("sf_frames", []))
        if sf:
            n(f"\n**SurfaceFlinger** (`{box.get('sf_layer')}`): {sf['quadros']} quadros, {sf['fps_media']:.1f} fps medio, pico {sf['fps_pico']} | "
              f"intervalo p50 {sf['iv_p50']:.1f} ms p95 {sf['iv_p95']:.1f} p99 {sf['iv_p99']:.1f} max {sf['iv_max']:.0f} | "
              f">33 ms: {sf['acima_33ms']}, >50 ms: {sf['acima_50ms']} | pronto->tela p50 {sf['pronto_para_tela_p50']:.1f} ms "
              f"p95 {sf['pronto_para_tela_p95']:.1f}")
        else:
            n("\nSurfaceFlinger: sem dados (camada nao achada ou `dumpsys` negado).")

    def base_env(self, extra):
        env = ["RE5_INPUT_SYNC=titlelogo", "RE5_INPUT_HOLD=20", f"RE5_INPUT_SCRIPT={SCRIPT}"]
        if not self.a.full:
            env.append("RE5_LEAN=1")
        return env + extra + self.a.extra

    def pass_fps(self, api=False):
        tag = "api" if api else "fps"
        env = self.base_env(["RE5_FPS_LOG=1"] + (["RE5_API_PROF=1", "RE5_MEMCPY_PROF=1"] if api else []))
        d, log, lc, ok = self.launch(tag, env)
        self.note(f"\n## Passe `{tag}` ({'tempo exato por chamada do HLE' if api else 'fps de referencia'})\n")
        if not ok:
            self.note("**O roteiro nao terminou** (jogo caiu ou travou); passe abortado.")
            self.stop(lc)
            return
        box = self.window(d, self.a.secs)
        time.sleep(2)
        text = open(log, encoding="utf-8", errors="replace").read()
        s = fps_summary(parse_fps_log(text)[:self.a.secs])   # so a janela medida: depois dela o log segue com menus/carregamento (60 fps falsos)
        if s:
            self.note(f"fps: **pico {s['pico']:.1f}**, **media {s['media']:.1f}**, mediana {s['mediana']:.1f}, p10 {s['p10']:.1f}, p90 {s['p90']:.1f} "
                      f"({s['n']} s) | draws/quadro {s['draws_quadro']:.0f} | ms por segundo: d3d9 {s['d3d9_ms']:.0f}, "
                      f"Present (espera da GPU) {s['present_ms']:.0f}, lock {s['lock_ms']:.0f}")
            self.note(f"base (commit inicial): pico {BASE_PEAK:.0f}, media {BASE_MEAN:.0f} -> diferenca pico {s['pico'] - BASE_PEAK:+.1f}, "
                      f"media {s['media'] - BASE_MEAN:+.1f}" + (" (inclui o custo da instrumentacao)" if api else ""))
            self.fps[tag] = s
        else:
            self.note("sem linhas de RE5_FPS_LOG no logcat.")
        self.report_common(box)
        if api:
            rows = parse_apiprof(text)
            self.note("\n**Tempo por chamada de sistema/D3D9 (inclusivo, com esperas; media dos relatorios de 10 s)**\n")
            self.note("| chamada | ms por segundo | chamadas/s | us/chamada |\n|---|---|---|---|")
            for r in rows[:40]:
                self.note(f"| `{r[0]}` | {r[1]:.2f} | {r[2]:.0f} | {r[3]:.2f} |")
            mc = parse_memcpyprof(text)
            if mc:
                self.note("\n**Chamadores do memcpy/memmove do CRT** (endereco de retorno no guest; acumulado)\n")
                self.note("| retorno | chamadas | bytes | medio | max | ms |\n|---|---|---|---|---|---|")
                for r in mc[:12]:
                    self.note(f"| 0x{r[0]} | {r[1]} | {r[2]} | {r[3]} | {r[4]} | {r[5]:.1f} |")
            for l in re.findall(r"d3d9 ms/s:.*|thunks/s:.*|wait.*top.*", text)[-3:]:
                self.note(f"    {l.strip()[:300]}")
        self.stop(lc)

    def pass_cpu(self):
        env = self.base_env([])
        d, log, lc, ok = self.launch("cpu", env)
        self.note("\n## Passe `cpu` (simpleperf por funcao, sem instrumento no jogo)\n")
        if not ok:
            self.note("**O roteiro nao terminou**; passe abortado.")
            self.stop(lc)
            return
        secs = min(self.a.secs, 45)
        cg = "dwarf,16384" if self.a.dwarf else "fp"
        rec = subprocess.Popen([ADB, "shell", f"simpleperf record --app {PKG} -e cpu-clock -f 1000 --call-graph {cg} "
                                f"--duration {secs} -o /data/local/tmp/sweep.data"], stdout=open(os.path.join(d, "simpleperf.txt"), "wb"),
                               stderr=subprocess.STDOUT)
        box = self.window(d, secs)
        rec.wait(timeout=240)
        adb("pull", "/data/local/tmp/sweep.data", os.path.join(d, "prof.data"), timeout=300)
        self.report_common(box)
        self.simpleperf_reports(d)
        stat = self.pmu_stat(d)
        self.note("\n**Contadores de hardware (simpleperf stat, 10 s)**\n\n" + stat)
        self.stop(lc)

    def pmu_stat(self, d):
        adb("shell", f"simpleperf list > /data/local/tmp/sp_list.txt 2>&1")
        open(os.path.join(d, "simpleperf_list.txt"), "w", encoding="utf-8").write(sh("cat /data/local/tmp/sp_list.txt"))
        evs = ["cpu-cycles", "instructions", "cache-references", "cache-misses", "branch-misses", "L1-dcache-loads",
               "L1-dcache-load-misses", "L1-icache-load-misses", "stalled-cycles-backend", "stalled-cycles-frontend"]
        for _ in range(len(evs)):   # tira o evento que o aparelho recusa e tenta de novo
            r = adb("shell", f"simpleperf stat --app {PKG} -e {','.join(evs)} --per-thread --duration 10 2>&1 | head -200",
                    timeout=120).stdout
            bad = re.search(r"Event type '([^']+)' is not supported", r)
            if not bad or bad[1] not in evs:
                break
            evs.remove(bad[1])
        open(os.path.join(d, "pmu_stat.txt"), "w", encoding="utf-8").write(r)
        if re.search(r"not supported|Permission|failed|Fail|error", r[:600], re.I) and "cpu-cycles" not in r[600:]:
            return "indisponivel neste aparelho sem root:\n\n```\n" + r[:500] + "\n```"
        # IPC por thread: pares cpu-cycles / instructions por tid
        cyc, ins = {}, {}
        for l in r.splitlines():
            m = re.match(r"\s*(\S+)\s+\(tid\s+(\d+)\)\s+([\d,]+)\s+(cpu-cycles|instructions)", l) or \
                re.match(r"\s*([\d,]+)\s+(cpu-cycles|instructions)\s*#?.*?(\S+)?\s*\(tid\s*(\d+)\)", l)
            if m and m[4] in ("cpu-cycles", "instructions"):
                (cyc if m[4] == "cpu-cycles" else ins)[(m[1], m[2])] = int(m[3].replace(",", ""))
        rows = [(k, v, ins[k], ins[k] / v) for k, v in cyc.items() if k in ins and v > 1e7]
        txt = "Saida crua em `pmu_stat.txt`."
        if rows:
            txt += "\n\n| thread | tid | ciclos | instrucoes | IPC |\n|---|---|---|---|---|\n" + NL.join(
                f"| {k[0]} | {k[1]} | {c:,} | {i:,} | {ipc:.2f} |" for k, c, i, ipc in sorted(rows, key=lambda x: -x[1])[:10])
        return txt

    def find_simpleperf(self):
        c = glob.glob(NDK + "/simpleperf/bin/windows/x86_64/simpleperf.exe") + glob.glob(NDK + "/simpleperf/bin/*/x86_64/simpleperf*")
        return c[0] if c else None

    def simpleperf_reports(self, d):
        sp = self.find_simpleperf()
        data = os.path.join(d, "prof.data")
        if not sp or not os.path.exists(data):
            self.note("simpleperf do NDK no PC nao achado ou prof.data nao veio; relatorio so no aparelho (`/data/local/tmp/sweep.data`).")
            return
        symfs = os.path.join(d, "symfs")
        os.makedirs(symfs, exist_ok=True)
        def rep(*args):
            return subprocess.run([sp, "report", "-i", data, "--symfs", symfs] + list(args), capture_output=True, text=True,
                                  errors="replace", timeout=300).stdout
        probe = rep("--sort", "dso", "-n")
        m = re.search(r"(/data/app/[^\s]*libre5\.so)", probe)
        unstr = self.a.unstripped
        if m and os.path.exists(unstr):
            dst = os.path.join(symfs, m[1].lstrip("/"))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if not os.path.exists(dst):
                import shutil
                shutil.copyfile(unstr, dst)
        elif not m:
            self.note("(libre5.so nao aparece como arquivo em /data/app: sem simbolos do jogo; use `--dwarf` ou instale com a lib extraida)")
        csv_all = rep("--csv", "--sort", "comm,tid,dso,symbol", "--percent-limit", "0.05")
        open(os.path.join(d, "report_all.csv"), "w", encoding="utf-8").write(csv_all)
        rows = parse_report_csv(csv_all)
        if not rows:
            self.note("relatorio vazio.")
            return
        by_thread = {}
        for r in rows:
            by_thread.setdefault((r.get("Command", "?"), r.get("Tid", "?")), []).append(r)
        tot = {k: sum(pct(x["Overhead"]) for x in v) for k, v in by_thread.items()}
        self.note("\n**Onde o tempo de CPU vai, por thread (% do total de amostras)**\n")
        self.note("| thread | tid | % |\n|---|---|---|")
        top = sorted(tot, key=lambda k: -tot[k])[:8]
        for k in top:
            self.note(f"| {k[0]} | {k[1]} | {tot[k]:.1f} |")
        for k in top[:4]:
            rs = by_thread[k]
            bk = {}
            for r in rs:
                b = bucket(r.get("Shared Object", ""), r.get("Symbol", ""))
                bk[b] = bk.get(b, 0) + pct(r["Overhead"])
            t = tot[k] or 1
            self.note(f"\n### {k[0]} (tid {k[1]}) por classe (% da propria thread)\n")
            self.note("| classe | % da thread |\n|---|---|")
            for b, v in sorted(bk.items(), key=lambda x: -x[1]):
                self.note(f"| {b} | {100 * v / t:.1f} |")
            self.note("\n| simbolo | classe | % da thread |\n|---|---|---|")
            for r in sorted(rs, key=lambda r: -pct(r["Overhead"]))[:25]:
                self.note(f"| `{r.get('Symbol', '')[:60]}` | {bucket(r.get('Shared Object', ''), r.get('Symbol', ''))} | {100 * pct(r['Overhead']) / t:.1f} |")
        main = next((k for k in top if k[0].startswith("re5-main")), top[0])
        for sym in ("memmove", "memcpy", "syscall"):
            txt = rep("--tids", main[1], "--symbols", sym, "-g", "caller", "--percent-limit", "0.5")
            open(os.path.join(d, f"chamadores_{sym}.txt"), "w", encoding="utf-8").write(txt)
        self.note(f"\nChamadores de `memmove`/`memcpy`/`syscall` na thread principal: `cpu/chamadores_*.txt` "
                  f"(precisam de unwind; com `fp` so aparecem se o libc tiver frame pointer, senao rode com `--dwarf`).")

    def pass_trace(self):
        d, log, lc, ok = self.launch("trace", self.base_env([]))
        self.note("\n## Passe `trace` (perfetto: estado das threads, clock de CPU/GPU, FrameTimeline)\n")
        if not ok:
            self.note("**O roteiro nao terminou**; passe abortado.")
            self.stop(lc)
            return
        cfg = """buffers { size_kb: 65536 fill_policy: RING_BUFFER }
buffers { size_kb: 8192 fill_policy: RING_BUFFER }
data_sources { config { name: "linux.ftrace" ftrace_config {
  ftrace_events: "sched/sched_switch" ftrace_events: "sched/sched_waking" ftrace_events: "sched/sched_wakeup"
  ftrace_events: "power/cpu_frequency" ftrace_events: "power/cpu_idle" ftrace_events: "power/gpu_frequency"
  ftrace_events: "gpu_mem/gpu_mem_total" ftrace_events: "task/task_newtask" ftrace_events: "task/task_rename"
  atrace_categories: "gfx" atrace_categories: "sched" atrace_categories: "freq" } } }
data_sources { config { name: "linux.process_stats" target_buffer: 1 process_stats_config { scan_all_processes_on_start: true proc_stats_poll_ms: 1000 } } }
data_sources { config { name: "android.surfaceflinger.frametimeline" target_buffer: 1 } }
duration_ms: 10000
"""
        r = adb("shell", "perfetto -c - --txt -o /data/misc/perfetto-traces/sweep.pftrace", inp=cfg, timeout=120)
        open(os.path.join(d, "perfetto_out.txt"), "w", encoding="utf-8").write(r.stdout + r.stderr)
        tr = os.path.join(d, "sweep.pftrace")
        adb("pull", "/data/misc/perfetto-traces/sweep.pftrace", tr, timeout=300)
        if not os.path.exists(tr) or os.path.getsize(tr) < 1000:
            self.note("perfetto falhou neste aparelho sem root (veja `trace/perfetto_out.txt`).")
        else:
            self.note(f"Trace de {os.path.getsize(tr) / 1e6:.1f} MB em `trace/sweep.pftrace` (abra em ui.perfetto.dev).")
            self.analyze_trace(tr)
        self.stop(lc)

    def analyze_trace(self, tr):
        try:
            from perfetto.trace_processor import TraceProcessor
        except ImportError:
            self.note("Analise automatica indisponivel (`pip install perfetto`); abra o arquivo na UI.")
            return
        tp = TraceProcessor(file_path=tr)
        q = tp.query("""select t.name as name, t.tid as tid, s.state as state, sum(s.dur) as dur
            from thread_state s join thread t using(utid) join process p using(upid)
            where p.name like '%re5%' group by t.tid, s.state""")
        acc = {}
        for r in q:
            a = acc.setdefault((r.name, r.tid), {})
            a[r.state] = a.get(r.state, 0) + r.dur
        rows = []
        for k, a in acc.items():
            tot = sum(a.values()) or 1
            rows.append((k[0], k[1], 100 * a.get("Running", 0) / tot, 100 * a.get("R", 0) / tot + 100 * a.get("R+", 0) / tot,
                         100 * a.get("S", 0) / tot, 100 * a.get("D", 0) / tot, tot / 1e9))
        self.note("\n**Estado das threads em 10 s** (Running = executando; Runnable = na fila sem nucleo; Sleeping = dormindo "
                  "esperando; D = disco/driver)\n\n| thread | tid | Running % | Runnable % | Sleeping % | D % |\n|---|---|---|---|---|---|")
        for r in sorted(rows, key=lambda r: -r[2])[:16]:
            self.note(f"| {r[0]} | {r[1]} | {r[2]:.1f} | {r[3]:.1f} | {r[4]:.1f} | {r[5]:.1f} |")
        try:
            q = tp.query("select count(*) c, avg(dur)/1e6 avg_ms, max(dur)/1e6 max_ms from actual_frame_timeline_slice")
            for r in q:
                if r.c:
                    self.note(f"\nFrameTimeline: {r.c} quadros do app, duracao media {r.avg_ms:.1f} ms, maxima {r.max_ms:.1f} ms")
        except Exception as e:   # tabela ausente em traces sem FrameTimeline
            self.note(f"\nFrameTimeline indisponivel: {e}")

    # -- execucao
    def run(self):
        self.fps = {}
        self.old_env = adb("shell", f"cat {GAME_DIR}/re5_env.txt").stdout
        os.makedirs(self.out, exist_ok=True)
        open(os.path.join(self.out, "re5_env.antes.txt"), "w", encoding="utf-8").write(self.old_env or "")   # copia de seguranca: um kill pula o finally
        self.note(f"# Varredura {time.strftime('%Y-%m-%d %H:%M')} | {sh('getprop ro.product.model').strip()} | "
                  f"Android {sh('getprop ro.build.version.release').strip()} | kernel {sh('uname -r').strip()}")
        self.note(f"Base (commit inicial, primeira cena do benchmark): pico {BASE_PEAK:.0f} fps, media {BASE_MEAN:.0f} fps.")
        try:
            for p in self.a.passes:
                {"fps": self.pass_fps, "api": lambda: self.pass_fps(True), "cpu": self.pass_cpu, "trace": self.pass_trace}[p]()
            if "fps" in self.fps and "api" in self.fps:
                f, a = self.fps["fps"], self.fps["api"]
                self.note(f"\n**Custo da instrumentacao (api vs fps)**: media {a['media'] - f['media']:+.1f} fps, pico {a['pico'] - f['pico']:+.1f}.")
        finally:
            adb("shell", f"cat > {GAME_DIR}/re5_env.txt", inp=self.old_env or "")
            adb("shell", f"am force-stop {PKG}")
            open(os.path.join(self.out, "RELATORIO.md"), "w", encoding="utf-8").write(NL.join(self.md) + NL)
            print(f"[*] re5_env.txt restaurado; relatorio em {os.path.join(self.out, 'RELATORIO.md')}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--passes", default="fps,api,cpu,trace")
    ap.add_argument("--secs", type=int, default=60)
    ap.add_argument("--full", action="store_true", help="com o Java do app (sem RE5_LEAN=1)")
    ap.add_argument("--dwarf", action="store_true", help="simpleperf com unwind DWARF (chamadores do libc; mais pesado)")
    ap.add_argument("--unstripped", default=None,
                    help="libre5.so sem strip do MESMO build do APK instalado (padrao: o mais novo em build/android-*/)")
    ap.add_argument("extra", nargs="*", help="CHAVE=VALOR para o re5_env.txt")
    a = ap.parse_args()
    if not a.unstripped:
        c = sorted(glob.glob(os.path.join(ROOT, "build", "android-*", "libre5.so")), key=os.path.getmtime)
        a.unstripped = c[-1] if c else ""
    a.passes = [p for p in a.passes.split(",") if p]
    bad = [p for p in a.passes if p not in ("fps", "api", "cpu", "trace")]
    if bad:
        sys.exit(f"passe desconhecido: {bad}")
    if sh("echo ok").strip() != "ok":
        sys.exit("adb sem aparelho autorizado")
    Sweep(a).run()


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    main()
