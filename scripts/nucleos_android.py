#!/usr/bin/env python3
"""Lê a gravação de scripts/nucleos_android.sh: quanto cada thread do jogo usa, em que núcleo e quanto espera na fila.

    python scripts/nucleos_android.py re5_nucleos.txt [--de HH:MM:SS --ate HH:MM:SS] [--top 14]

"uso" é % de UM núcleo; "fila" é % do tempo em que a thread estava pronta mas sem núcleo (disputa); "grandes" é a fração das
amostras em que ela estava no grupo de núcleos mais rápido.
"""
import argparse
import re

HZ = 100.0   # USER_HZ do Android


def parse(text):
    """-> (grupos, amostras). grupos: {policy: (cpus, max_khz)}; amostra: dict t, hora, clock, gpu, th."""
    groups, out, cur = {}, [], None
    for line in text.splitlines():
        k, _, rest = line.partition(" ")
        f = rest.split()
        if k == "P" and len(f) >= 3:
            groups[int(f[0])] = ([int(x) for x in f[1].split(",") if x], int(f[2]))
        elif k == "T" and len(f) >= 2:
            cur = {"t": float(f[0]), "hora": f[1], "clock": {}, "gpu": None, "th": {}}
            out.append(cur)
        elif cur is None:
            continue
        elif k == "C" and len(f) >= 2:
            cur["clock"][int(f[0])] = (int(f[1]), int(f[2]) if len(f) > 2 else 0)
        elif k == "G" and len(f) >= 3:
            cur["gpu"] = tuple(int(x) for x in f[:3])
        elif k == "S":
            m = re.match(r"(\d+) \((.*)\) (.*)$", rest)   # o nome pode ter espaço e parêntese
            v = m.group(3).split() if m else []
            if len(v) >= 37:
                cur["th"].setdefault(int(m.group(1)), {}).update(
                    nome=m.group(2), cpu=(int(v[11]) + int(v[12])) / HZ, nucleo=int(v[36]))
        elif k == "W":
            m = re.match(r"(\d+)/schedstat:(\d+) (\d+)", rest)
            if m:
                cur["th"].setdefault(int(m.group(1)), {})["fila"] = int(m.group(3)) / 1e9
    return groups, out


def big_cpus(groups):
    if len({g[1] for g in groups.values()}) < 2:
        return set()
    lo = min(g[1] for g in groups.values())
    return {c for cpus, mx in groups.values() if mx > lo for c in cpus}


def summary(groups, samples):
    """Médias entre a primeira e a última amostra: (segundos, threads, clocks, gpu)."""
    big, acc, wall = big_cpus(groups), {}, 0.0
    for a, b in zip(samples, samples[1:]):
        dt = b["t"] - a["t"]
        if not 0 < dt < 10:   # jogo fechado no meio
            continue
        wall += dt
        for tid, y in b["th"].items():
            x = a["th"].get(tid)
            if not x or "cpu" not in x or "cpu" not in y or y["cpu"] < x["cpu"]:
                continue
            r = acc.setdefault(tid, dict(nome=y["nome"], cpu=0.0, fila=0.0, n=0, big=0))
            r["nome"] = y["nome"]
            r["cpu"] += y["cpu"] - x["cpu"]
            r["fila"] += max(0.0, y.get("fila", 0) - x.get("fila", 0))
            r["n"] += 1
            r["big"] += y["nucleo"] in big
    th = [dict(tid=t, nome=r["nome"], uso=100 * r["cpu"] / wall, fila=100 * r["fila"] / wall, grandes=100 * r["big"] / r["n"])
          for t, r in acc.items() if wall and r["n"]]
    th.sort(key=lambda r: -r["uso"])
    clocks = {p: sum(s["clock"][p][0] for s in samples if p in s["clock"]) / 1000 / max(1, sum(p in s["clock"] for s in samples))
              for p in groups}
    g = [s["gpu"] for s in samples if s["gpu"]]
    gpu = tuple(sum(x[i] for x in g) / len(g) / d for i, d in ((0, 1), (1, 1000), (2, 1000))) if g else None
    return wall, th, clocks, gpu


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("arquivo")
    ap.add_argument("--de", default="00:00:00")
    ap.add_argument("--ate", default="99")
    ap.add_argument("--top", type=int, default=14)
    a = ap.parse_args()
    groups, s = parse(open(a.arquivo, encoding="utf-8", errors="replace").read())
    s = [x for x in s if a.de <= x["hora"] <= a.ate]
    if len(s) < 2:
        raise SystemExit("menos de 2 amostras nesse trecho: o jogo estava aberto?")
    wall, th, clocks, gpu = summary(groups, s)
    print("%s a %s: %.0f s medidos, %d amostras" % (s[0]["hora"], s[-1]["hora"], wall, len(s)))
    for p, mhz in sorted(clocks.items()):
        print("  núcleos %s: %4.0f MHz em média (máx. %d)" % (",".join(map(str, groups[p][0])), mhz, groups[p][1] // 1000))
    if gpu:
        print("  GPU: uso %.0f%%, %.0f MHz em média, teto %.0f MHz" % gpu)
    print("  CPU do jogo: %.2f núcleos; tempo na fila: %.2f" % (sum(r["uso"] for r in th) / 100, sum(r["fila"] for r in th) / 100))
    print("  %-18s %6s %6s %8s" % ("thread", "uso%", "fila%", "grandes%"))
    for r in th[:a.top]:
        print("  %-18s %6.1f %6.1f %8.0f" % (r["nome"], r["uso"], r["fila"], r["grandes"]))


if __name__ == "__main__":
    main()
