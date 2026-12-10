#!/usr/bin/env python3
"""Linha do tempo da rotação da tela no celular: o que muda quando o fps sobe depois de girar.

Investigação do pico de fps após a rotação (docs/INVESTIGACAO_ROTACAO_FPS.md). Sem root e sem
injetar nada; funciona com a DXVK e com o vk2. Junta, num relógio só (epoch do celular):

  - logcat (RE5Native/DXVK): fps do jogo (linha "fps X (Present N)" do RE5_FPS_LOG), as linhas
    "por s" e "apresentação por s" do vk2 (GPU, esperas, VK_GOOGLE_display_timing, SUBOPTIMAL), a
    linha "re5 present" da DXVK e o instante de cada rotação ("orientação da tela", user32.c);
  - amostrador no próprio celular (a cada 0,5 s): período da tela (dumpsys SurfaceFlinger --latency),
    clock e uso da GPU, frequência dos núcleos 0/4/7, temperatura mais alta;
  - os quadros da camada do jogo no SurfaceFlinger (--latency <camada>, ~1 por s): quando cada quadro
    foi de fato para a tela. Dá o fps na tela e o intervalo em vsyncs, para qualquer renderizador;
  - fotos do `dumpsys SurfaceFlinger` (tipo de composição da camada: DEVICE = sobreposição do HWC,
    CLIENT = a GPU compõe; transformação; modo da tela) no começo, 1 s e 10 s depois de cada
    rotação e no fim.

Uso (no launcher, em Avançado: RE5_FPS_LOG=1; jogo na cena de teste, parado):

    python scripts/android_rotation_probe.py --secs 120 --label dxvk_rot
    # espere ~20 s, gire o celular, espere o fps voltar (~40 s), gire de novo...

Grava em work/android/rotacao_<label>/: timeline.csv (uma linha por segundo), report.txt (médias
antes / pico / queda / depois de cada rotação), sf_*.txt (fotos do SurfaceFlinger) e logcat.txt.
"""
import argparse
import csv
import os
import re
import shutil
import statistics
import subprocess
import sys
import threading
import time

PKG = "com.re5.recompiled"
LOG_TAGS = ["RE5Native:I", "DXVK:I", "*:S"]

# Amostrador no celular: uma linha "S" a cada 0,5 s; a cada 2 voltas, os quadros da camada ("L"..."E").
SAMPLER = r'''
L="$1"
i=0
while true; do
  t=$(date +%s.%N)
  gc=$(cat /sys/kernel/gpu/gpu_clock 2>/dev/null | tr -d ' \n'); gb=$(cat /sys/kernel/gpu/gpu_busy 2>/dev/null | tr -d ' %\n')
  c0=$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null)
  c4=$(cat /sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq 2>/dev/null)
  c7=$(cat /sys/devices/system/cpu/cpu7/cpufreq/scaling_cur_freq 2>/dev/null)
  rp=$(dumpsys SurfaceFlinger --latency 2>/dev/null | head -n 1 | tr -d ' \r')
  tz=$(cat /sys/class/thermal/thermal_zone*/temp 2>/dev/null | sort -n | tail -n 1)
  ro=$(dumpsys window displays 2>/dev/null | grep -m1 -oE "mDisplayRotation=ROTATION_[0-9]+" | grep -oE "[0-9]+$")
  gm=$(cat /sys/kernel/gpu/gpu_max_clock 2>/dev/null | tr -d ' \n')
  th=$(dumpsys thermalservice 2>/dev/null | grep -m1 -oE "Thermal Status: [0-9]+" | grep -oE "[0-9]+$")
  echo "S $t ${gc:--1} ${gb:--1} ${c0:--1} ${c4:--1} ${c7:--1} ${rp:--1} ${tz:--1} ${ro:--1} ${gm:--1} ${th:--1}"
  df=""
  for f in /sys/class/devfreq/*/cur_freq; do n=${f%/cur_freq}; n=${n##*/}; v=$(cat "$f" 2>/dev/null); df="$df $n=${v:--1}"; done
  echo "D $t$df"
  if [ -n "$L" ] && [ $((i % 2)) -eq 0 ]; then
    echo "L $(date +%s.%N)"; dumpsys SurfaceFlinger --latency "$L" 2>/dev/null; echo "E"
  fi
  i=$((i + 1))
  sleep 0.5
done
'''

# Pico visto no A54: ~2 s depois de girar (impulso de clock do sistema), então volta.
PHASES = (("antes", -10.0, 0.0), ("pico", 0.0, 2.5), ("queda", 2.5, 10.0), ("depois", 10.0, 30.0))

# ---- análise (sem adb: testada em tests/python/test_android_rotation_probe.py) ----

LOGCAT_TS = re.compile(r"^\s*(\d+\.\d+)\s+")
FPS_RE = re.compile(r"\bfps ([\d.]+) \(Present \d+\)")
PAIR_RE = re.compile(r"\b([a-z][a-z_]*) (-?\d+(?:\.\d+)?)\b")
VSYNC_RE = re.compile(r"\b(1|2|3|4\+):(\d+)")
ORIENT_RE = re.compile(r"orientação da tela: (\d+)")
DXVK_RE = re.compile(r"re5 present \(ms por s, chamadas por s\):(.*)")


def parse_log_line(line):
    """Uma linha do `logcat -v epoch` -> (t, tipo, dados) ou None.

    tipos: "fps" {fps}, "vk2" {quadros, gpu_ms...}, "vk2p" {tela_ms, ..., vsync1..vsync4}, "dxvk"
    {queue_present...}, "rot" {orientacao}."""
    m = LOGCAT_TS.match(line)
    if not m:
        return None
    t = float(m.group(1))
    if (o := ORIENT_RE.search(line)):
        return t, "rot", {"orientacao": int(o.group(1))}
    if (f := FPS_RE.search(line)):
        return t, "fps", {"fps": float(f.group(1))}
    if "apresentação por s:" in line:
        body = line.split("apresentação por s:", 1)[1]
        d = {k: float(v) for k, v in PAIR_RE.findall(body)}
        for k, v in VSYNC_RE.findall(body):
            d["vsync" + k.rstrip("+")] = float(v)
        return t, "vk2p", d
    if "por s: quadros" in line:
        body = line.split("por s:", 1)[1]
        return t, "vk2", {k: float(v) for k, v in PAIR_RE.findall(body)}
    if (x := DXVK_RE.search(line)):
        return t, "dxvk", {k: float(v) for k, v in PAIR_RE.findall(x.group(1))}
    return None


def parse_sample(line):
    """Linha "S" do amostrador -> dict (valores -1 = não legível)."""
    p = line.split()
    if len(p) < 9 or p[0] != "S":
        return None

    def num(s):
        try:
            return float(s)
        except ValueError:
            return -1.0
    t, gc, gb, c0, c4, c7, rp, tz = (num(x) for x in p[1:9])
    ro = num(p[9]) if len(p) > 9 else -1.0             # rotação da tela em graus (90/270 em paisagem)
    gm = num(p[10]) if len(p) > 10 else -1.0           # teto dinâmico do clock da GPU (térmico/energia), kHz
    th = num(p[11]) if len(p) > 11 else -1.0           # estado térmico do Android (0 nenhum ... 2 moderado ...)
    gpu_mhz = gc / 1000.0 if gc > 0 else -1.0          # Exynos: kHz
    temp = tz / 1000.0 if tz > 1000 else tz            # m°C ou °C
    return {"t": t, "gpu_mhz": gpu_mhz, "gpu_busy": gb, "cpu0_mhz": c0 / 1000.0 if c0 > 0 else -1.0,
            "cpu4_mhz": c4 / 1000.0 if c4 > 0 else -1.0, "cpu7_mhz": c7 / 1000.0 if c7 > 0 else -1.0,
            "tela_ms": rp / 1e6 if rp > 0 else -1.0, "temp_c": temp, "rotacao_tela": ro,
            "gpu_teto_mhz": gm / 1000.0 if gm > 0 else -1.0, "termico": th}


def rotations_from_samples(samples):
    """Instantes (epoch) em que a rotação da tela mudou, pelo amostrador (funciona sem o runtime novo)."""
    out, last = [], None
    for s in samples:
        ro = s.get("rotacao_tela", -1.0)
        if ro < 0:
            continue
        if last is not None and ro != last:
            out.append(s["t"])
        last = ro
    return out


def step_bins(points, t_lo, t_hi):
    """Contador em degraus (instante, valor) -> valor no meio de cada segundo inteiro em [t_lo, t_hi)."""
    pts = sorted(points)
    out, j, cur = {}, 0, None
    for s in range(int(t_lo), int(t_hi) + 1):
        mid = s + 0.5
        while j < len(pts) and pts[j][0] <= mid:
            cur = pts[j][1]
            j += 1
        if cur is not None:
            out[s] = cur
    return out


def counter_key(name):
    """Nome de contador do Perfetto -> coluna curta (pf_mif, pf_int, pf_gpu...)."""
    low = name.lower()
    if "devfreq_" in low:
        return "pf_" + low.split("devfreq_", 1)[1].split()[0]
    if "gpu" in low:
        return "pf_gpu"
    return "pf_" + re.sub(r"[^a-z0-9]+", "_", low).strip("_")


PERFETTO_CFG = """buffers: { size_kb: 32768 fill_policy: RING_BUFFER }
data_sources: { config { name: "linux.ftrace" ftrace_config {
  ftrace_events: "devfreq/devfreq_frequency"
  ftrace_events: "power/gpu_frequency"
  ftrace_events: "power/cpu_frequency"
} } }
duration_ms: %d
"""


def perfetto_bins(path, t_end=None):
    """Trace do Perfetto -> {segundo epoch: {pf_mif: MHz, pf_int: MHz, pf_gpu: MHz, ...}}. Um devfreq só
    gera evento quando muda: o último valor vale até t_end (fim da gravação, epoch)."""
    from perfetto.trace_processor import TraceProcessor
    tp = TraceProcessor(trace=path)
    off = None
    for r in tp.query("select clock_name, clock_value, ts from clock_snapshot"):
        if r.clock_name and "REALTIME" in r.clock_name.upper() and "COARSE" not in r.clock_name.upper():
            off = (r.clock_value - r.ts) / 1e9
            break
    if off is None:
        tp.close()
        return {}
    tracks = {}
    q = ("select t.name as name, c.ts as ts, c.value as value from counter c "
         "join counter_track t on c.track_id = t.id")
    for r in tp.query(q):
        if not r.name or ("freq" not in r.name.lower() and "devfreq" not in r.name.lower()):
            continue
        if "cpu" in r.name.lower() and "devfreq" not in r.name.lower():
            continue   # CPU já vem do amostrador
        if r.name.lower() == "gpufreq":
            v = r.value                                            # power/gpu_frequency: já em MHz
        else:
            v = r.value / 1e6 if r.value >= 1e8 else r.value / 1e3   # Hz ou kHz -> MHz
        tracks.setdefault(counter_key(r.name), []).append((r.ts / 1e9 + off, v))
    tp.close()
    out = {}
    for key, pts in tracks.items():
        lo, hi = min(p[0] for p in pts), max(p[0] for p in pts)
        for s, v in step_bins(pts, lo, max(hi, t_end or hi)).items():
            out.setdefault(s, {})[key] = v
    return out


def parse_devfreq(line):
    """Linha "D" do amostrador: frequência de cada domínio devfreq (MIF = barramento de memória, INT,
    às vezes a GPU) -> {"t", "df_<nome>": MHz}. A DXVK e o vk2 dobram o fps depois da rotação com o
    clock da GPU quase igual: o barramento de memória é o suspeito que o overlay não mostra."""
    p = line.split()
    if len(p) < 2 or p[0] != "D":
        return None
    try:
        out = {"t": float(p[1])}
    except ValueError:
        return None
    for item in p[2:]:
        name, _, val = item.partition("=")
        try:
            v = float(val)
        except ValueError:
            continue
        if v < 0:
            continue
        short = name.rsplit("devfreq_", 1)[-1] if "devfreq_" in name else name.rsplit(".", 1)[-1]
        out["df_" + short] = v / 1e6 if v >= 1e8 else v / 1e3   # Hz ou kHz -> MHz
    return out


def parse_latency(text):
    """Saída de `dumpsys SurfaceFlinger --latency <camada>` -> (período_ns, [(desejado, real, pronto)]).
    Linhas zeradas ou pendentes (INT64_MAX) ficam de fora."""
    lines = [ln.split() for ln in text.strip().splitlines() if ln.strip()]
    if not lines or len(lines[0]) != 1:
        return 0, []
    try:
        period = int(lines[0][0])
    except ValueError:
        return 0, []
    frames = []
    for p in lines[1:]:
        if len(p) != 3:
            continue
        try:
            a, b, c = (int(x) for x in p)
        except ValueError:
            continue
        if b <= 0 or b >= (1 << 62):
            continue
        frames.append((a, b, c))
    return period, frames


def merge_frames(known, frames):
    """Junta os quadros de várias leituras (cada leitura repete ~127 quadros), sem duplicar."""
    for f in frames:
        known[f[1]] = f
    return known


def clock_offset(snapshots):
    """Epoch - CLOCK_MONOTONIC (s), pelas leituras da camada: o último quadro real de cada leitura foi
    para a tela pouco antes do `date` que a precede ou segue; o menor (epoch - último) é o melhor.
    snapshots: [(epoch_da_leitura, [quadros])]."""
    best = None
    for t_epoch, frames in snapshots:
        if not frames:
            continue
        last = max(f[1] for f in frames) / 1e9
        off = t_epoch - last
        if best is None or off < best:
            best = off
    return best


def frame_bins(frames, offset, period_ns):
    """Quadros na tela por segundo (epoch inteiro) -> {s: {fps_tela, intervalo_ms, v1..v4}}."""
    out = {}
    times = sorted(f[1] for f in frames)
    for prev, cur in zip(times, times[1:]):
        s = int(cur / 1e9 + offset)
        b = out.setdefault(s, {"fps_tela": 0, "ints": [], "v1": 0, "v2": 0, "v3": 0, "v4": 0})
        b["fps_tela"] += 1
        iv = cur - prev
        if iv < 1e9:
            b["ints"].append(iv / 1e6)
            if period_ns > 0:
                k = max(1, min(4, int(iv / period_ns + 0.5)))
                b["v%d" % k] += 1
    for b in out.values():
        ints = b.pop("ints")
        b["intervalo_ms"] = statistics.fmean(ints) if ints else -1.0
    return out


def build_timeline(events, samples, fbins):
    """Uma linha por segundo com tudo o que se mediu naquele segundo (médias quando há várias)."""
    rows = {}

    def put(s, key, val):
        rows.setdefault(s, {}).setdefault(key, []).append(val)
    for t, kind, d in events:
        s = int(t)
        if kind == "rot":
            put(s, "rotacao", d["orientacao"])
            continue
        for k, v in d.items():
            put(s, k if kind == "fps" else f"{kind}.{k}", v)
    for smp in samples:
        s = int(smp["t"])
        for k, v in smp.items():
            if k != "t" and v >= 0:
                put(s, k, v)
    for s, b in fbins.items():
        for k, v in b.items():
            if v >= 0:
                put(s, k, v)
    return {s: {k: statistics.fmean(v) for k, v in cols.items()} for s, cols in sorted(rows.items())}


def phase_table(timeline, rotations, keys):
    """Médias de cada fase (antes/pico/queda/depois) em volta de cada rotação."""
    out = []
    for i, tr in enumerate(rotations):
        nxt = rotations[i + 1] if i + 1 < len(rotations) else float("inf")
        for name, a, b in PHASES:
            lo, hi = tr + a, min(tr + b, nxt) if b > 0 else tr + b
            row = {"rotacao": i + 1, "fase": name}
            for k in keys:
                vals = [r[k] for s, r in timeline.items() if lo <= s < hi and k in r]
                row[k] = statistics.fmean(vals) if vals else None
            out.append(row)
    return out


def composition_rows(dump):
    """Linhas da camada do jogo na tabela do HWC do `dumpsys SurfaceFlinger`: [(tipo, transformação)]."""
    lines = dump.splitlines()
    out = []
    for i, ln in enumerate(lines[:-1]):
        if PKG in ln and "SurfaceView" in ln and "|" not in ln:
            nxt = lines[i + 1]
            cols = [c.strip() for c in nxt.split("|")]
            if len(cols) >= 4:
                out.append((cols[2], cols[3]))
    return out


# ---- coleta (adb) ----

def adb(serial):
    exe = shutil.which("adb") or os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk",
                                              "platform-tools", "adb.exe")
    return [exe] + (["-s", serial] if serial else [])


def find_layer(base):
    out = subprocess.run(base + ["shell", "dumpsys SurfaceFlinger --list"], capture_output=True, text=True,
                         errors="replace").stdout
    return pick_layer(out)


def pick_layer(listing):
    """Camada do jogo na saída de `dumpsys SurfaceFlinger --list`. Android 16 lista
    "RequestedLayerState{<nome> parentId=...}"; o --latency quer só o <nome>."""
    cands = []
    for ln in listing.splitlines():
        ln = ln.strip()
        m = re.match(r"RequestedLayerState\{(.+?) parentId=", ln)
        name = m.group(1) if m else ln
        if PKG in name and "SurfaceView" in name and "Background" not in name:
            cands.append(name)
    cands.sort(key=lambda s: ("BLAST" not in s, len(s)))
    return cands[0] if cands else ""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--secs", type=float, default=120.0)
    ap.add_argument("--label", default="base")
    ap.add_argument("--serial", default="")
    ap.add_argument("--out", default="")
    ap.add_argument("--no-perfetto", action="store_true", help="sem o trace de frequências (MIF/INT/GPU)")
    a = ap.parse_args()
    base = adb(a.serial)
    out_dir = a.out or os.path.join("work", "android", f"rotacao_{a.label}")
    os.makedirs(out_dir, exist_ok=True)

    layer = find_layer(base)
    print(f"camada do jogo: {layer or '(não achada: sem fps na tela; o jogo está aberto?)'}")
    script = os.path.join(out_dir, "sampler.sh")
    with open(script, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(SAMPLER)
    remote = "/data/local/tmp/re5_rotation_sampler.sh"
    subprocess.run(base + ["push", script, remote], capture_output=True, check=True)
    pf_remote = "/data/misc/perfetto-traces/re5_rotation.pftrace"
    pf = None
    if not a.no_perfetto:   # frequências pelo kernel (MIF/INT/GPU): o sysfs delas é negado ao adb sem root
        pf = subprocess.Popen(base + ["shell", f"perfetto --txt -c - -o {pf_remote}"], stdin=subprocess.PIPE,
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        pf.stdin.write(PERFETTO_CFG % int((a.secs + 15) * 1000))
        pf.stdin.close()
    t_start = time.time()   # relógio do PC: só para durar --secs e agendar as fotos
    log = subprocess.Popen(base + ["logcat", "-v", "epoch", "-T", "1"] + LOG_TAGS, stdout=subprocess.PIPE,
                           text=True, errors="replace")
    smp = subprocess.Popen(base + ["shell", "sh", remote, "'" + layer.replace("'", "") + "'"],
                           stdout=subprocess.PIPE, text=True, errors="replace")
    events, samples, snaps, raw_log, rot_pc = [], [], [], [], []
    lock = threading.Lock()

    def read_log():
        for line in log.stdout:
            raw_log.append(line)
            ev = parse_log_line(line)
            if ev:
                with lock:
                    events.append(ev)
                if ev[1] == "rot":
                    print(f"  rotação: orientação {ev[2]['orientacao']} ({time.time() - t_start:.0f} s de gravação)")

    def read_smp():
        cur, last_ro = None, None
        for line in smp.stdout:
            if line.startswith("S ") or line.startswith("D "):
                s = parse_sample(line) if line[0] == "S" else parse_devfreq(line)
                if s:
                    with lock:
                        samples.append(s)
                    ro = s.get("rotacao_tela", -1.0)
                    if ro >= 0:
                        if last_ro is not None and ro != last_ro:
                            with lock:
                                rot_pc.append(time.time())
                            print(f"  rotação da tela: {last_ro:.0f} -> {ro:.0f} ({time.time() - t_start:.0f} s de gravação)")
                        last_ro = ro
            elif line.startswith("L "):
                cur = (float(line.split()[1]), [])
            elif line.startswith("E") and cur:
                period, frames = parse_latency("".join(cur[1]))
                with lock:
                    snaps.append((cur[0], period, frames))
                cur = None
            elif cur is not None:
                cur[1].append(line)
    for fn in (read_log, read_smp):
        threading.Thread(target=fn, daemon=True).start()

    def sf_photo(tag):
        dump = subprocess.run(base + ["shell", "dumpsys SurfaceFlinger"], capture_output=True, text=True,
                              errors="replace").stdout
        with open(os.path.join(out_dir, f"sf_{tag}.txt"), "w", encoding="utf-8") as fh:
            fh.write(dump)
        rows = composition_rows(dump)
        print(f"  SurfaceFlinger ({tag}): " + (", ".join(f"{c} {tr}" for c, tr in rows) or "camada não achada"))
        return rows

    photos = {"inicio": sf_photo("inicio")}
    pending = []   # (instante, rótulo)
    seen_rot = 0
    print(f"gravando {a.secs:.0f} s; gire o celular depois de ~20 s e espere o fps voltar entre rotações")
    while time.time() - t_start < a.secs:
        time.sleep(0.2)
        with lock:
            rots = list(rot_pc)   # instante em que o PC viu a rotação (o relógio do celular é outro)
        for tr in rots[seen_rot:3]:
            pending += [(tr + 1.0, f"rot{seen_rot + 1}_1s"), (tr + 10.0, f"rot{seen_rot + 1}_10s")]
            seen_rot += 1
        seen_rot = max(seen_rot, len(rots))
        now = time.time()
        for item in [p for p in pending if p[0] <= now]:
            photos[item[1]] = sf_photo(item[1])
            pending.remove(item)
    photos["fim"] = sf_photo("fim")
    smp.kill()
    log.kill()
    subprocess.run(base + ["shell", "pkill -f re5_rotation_sampler; rm -f " + remote], capture_output=True)
    time.sleep(0.3)

    with lock:
        ev, sm, sn = list(events), list(samples), list(snaps)
    with open(os.path.join(out_dir, "logcat.txt"), "w", encoding="utf-8") as fh:
        fh.writelines(raw_log)
    frames = {}
    for _, _, fr in sn:
        merge_frames(frames, fr)
    period = next((p for _, p, _ in reversed(sn) if p > 0), 0)
    offset = clock_offset([(t, fr) for t, _, fr in sn])
    fb = frame_bins(list(frames.values()), offset, period) if offset is not None else {}
    if pf is not None:
        print("esperando o Perfetto terminar...")
        try:
            pf.wait(timeout=60)
        except subprocess.TimeoutExpired:
            pf.kill()
        local = os.path.join(out_dir, "freq.pftrace")
        subprocess.run(base + ["pull", pf_remote, local], capture_output=True)
        if os.path.exists(local):
            try:
                t_end = sm[-1]["t"] if sm else None
                for s, d in perfetto_bins(local, t_end).items():
                    fb.setdefault(s, {}).update(d)
            except Exception as e:  # noqa: BLE001 - a análise do resto vale sem o Perfetto
                print(f"Perfetto não lido: {e}")
        else:
            print("Perfetto não gravou: " + (pf.stderr.read() if pf.stderr else "")[-400:])
    # rotações: a linha do runtime novo e, sempre, a mudança de rotação vista pelo amostrador
    ev = ev + [(t, "rot", {"orientacao": -1}) for t in rotations_from_samples(sm)
               if not any(abs(t - e[0]) < 2.0 for e in ev if e[1] == "rot")]
    tl = build_timeline(ev, sm, fb)
    keys = sorted({k for r in tl.values() for k in r})
    t_dev0 = sm[0]["t"] if sm else (min(tl) if tl else 0)   # relógio do celular
    with open(os.path.join(out_dir, "timeline.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["t_rel_s"] + keys)
        for s, r in tl.items():
            w.writerow([f"{s - t_dev0:.0f}"] + [f"{r[k]:.2f}" if k in r else "" for k in keys])

    rots = sorted(e[0] for e in ev if e[1] == "rot")
    main_keys = [k for k in ("fps", "vk2.quadros", "fps_tela", "intervalo_ms", "v1", "v2", "v3", "v4", "tela_ms",
                             "vk2p.tela_ms", "vk2.gpu_ms", "vk2.acquire_ms", "vk2.fence_ms", "vk2.em_voo_ms",
                             "vk2.queue_present_ms", "vk2.thread_present_ms", "vk2p.jogo_ms", "vk2p.present_ms",
                             "vk2p.espera_compositor_ms", "vk2p.margem_ms", "vk2p.subopt_present",
                             "dxvk.queue_present", "dxvk.espera_present", "dxvk.acquire_jogo", "gpu_mhz", "gpu_teto_mhz",
                             "termico", "gpu_busy",
                             "cpu0_mhz", "cpu4_mhz", "cpu7_mhz", "temp_c") if k in keys]
    main_keys += [k for k in keys if k.startswith("df_") or k.startswith("pf_")]
    lines = [f"rotação da tela: {len(rots)} rotações em {a.secs:.0f} s; camada '{layer}'",
             f"período da tela no fim: {period / 1e6:.2f} ms; relógio epoch-monotônico: {offset}", ""]
    for tag, rows in photos.items():
        lines.append(f"SurfaceFlinger {tag}: " + (", ".join(f"{c} {tr}" for c, tr in rows) or "camada não achada"))
    lines.append("")
    if rots:
        tab = phase_table(tl, rots, main_keys)
        lines.append("rot fase   " + " ".join(f"{k:>14}" for k in main_keys))
        for r in tab:
            lines.append(f"{r['rotacao']:>3} {r['fase']:<6} " + " ".join(
                f"{r[k]:>14.2f}" if r[k] is not None else f"{'-':>14}" for k in main_keys))
    else:
        lines.append("nenhuma rotação registrada (a linha 'orientação da tela' só existe no runtime novo)")
    report = "\n".join(lines) + "\n"
    with open(os.path.join(out_dir, "report.txt"), "w", encoding="utf-8") as fh:
        fh.write(report)
    sys.stdout.write(report)
    print(f"gravado em {out_dir}")


if __name__ == "__main__":
    main()
