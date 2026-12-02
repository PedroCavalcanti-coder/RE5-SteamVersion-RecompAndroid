#!/usr/bin/env python3
"""A/B de chaves RE5_* no A54, na primeira cena do benchmark, com rodadas intercaladas (2026-11-23).

Cada variante e uma lista de CHAVE=VALOR do re5_env.txt (vazia = "base"). As rodadas rodam em ordem
circular (base, A, B, ..., base, A, B...) para a temperatura e o cache nao favorecerem ninguem. Por rodada:
  - fps do RE5_FPS_LOG nos `secs` segundos depois do roteiro (media, mediana, p10, p90);
  - fps do SurfaceFlinger na mesma janela (independe do log do jogo);
  - draws por quadro, para ver se as rodadas cairam no mesmo trecho (se divergir muito, descarte).
O relatorio final ordena as variantes pela media de fps e mostra o espalhamento entre rodadas: diferenca menor
que o espalhamento e ruido. O re5_env.txt do aparelho e restaurado no fim.

Uso: ab_matrix.py <pasta> [--runs 2] [--secs 60] [--variants "A=1 B=2;C=3"] [--full]
Sem --variants usa a lista padrao (as chaves de CPU/espera/afinidade que ja existem no runtime).
"""
import argparse
import importlib.util
import os
import statistics as st
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("sweep_total", os.path.join(HERE, "sweep_total.py"))
sw = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sw)

DEFAULT = [
    "",
    "RE5_CPUS=4", "RE5_CPUS=6",
    "RE5_SLEEP_TICK_US=0", "RE5_SLEEP_TICK_US=300",
    "RE5_WAIT_SPIN=0", "RE5_WAIT_SPIN=20000",
    "RE5_HLE_SPIN=0", "RE5_HLE_SPIN=8000",
    "RE5_PIN_RENDER=1", "RE5_WORKER_BIG=1",
]


def parse_variants(text):
    return [v.strip() for v in text.split(";")]


def summarize(runs):
    """runs: lista de dicts por rodada -> media das medias, espalhamento (max-min) e demais."""
    m = [r["media"] for r in runs]
    return {"media": st.mean(m), "spread": max(m) - min(m), "p10": st.mean(r["p10"] for r in runs),
            "sf": st.mean(r["sf"] for r in runs if r["sf"]) if any(r["sf"] for r in runs) else 0.0,
            "draws": st.mean(r["draws"] for r in runs), "n": len(runs)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--runs", type=int, default=2)
    ap.add_argument("--secs", type=int, default=60)
    ap.add_argument("--variants", default=None)
    ap.add_argument("--full", action="store_true")
    a = ap.parse_args()
    variants = parse_variants(a.variants) if a.variants else DEFAULT
    if sw.sh("echo ok").strip() != "ok":
        sys.exit("adb sem aparelho autorizado")
    args = argparse.Namespace(out=a.out, full=a.full, extra=[], secs=a.secs, passes=[], dwarf=False, unstripped="")
    s = sw.Sweep(args)
    s.old_env = sw.adb("shell", f"cat {sw.GAME_DIR}/re5_env.txt").stdout
    os.makedirs(a.out, exist_ok=True)
    open(os.path.join(a.out, "re5_env.antes.txt"), "w", encoding="utf-8").write(s.old_env or "")   # copia de seguranca: um kill pula o finally
    res = {v: [] for v in variants}
    lines = [f"# A/B {time.strftime('%Y-%m-%d %H:%M')} | {a.runs} rodadas x {len(variants)} variantes | {a.secs} s por rodada\n"]
    try:
        for r in range(a.runs):
            for v in variants:
                name = (v or "base").replace(" ", "_").replace("=", "-")
                extra = v.split() if v else []
                tag = f"r{r}_{name}"
                print(f"[*] rodada {r + 1}/{a.runs}: {v or 'base'}", flush=True)
                d, log, lc, ok = s.launch(tag, s.base_env(["RE5_FPS_LOG=1"] + extra))
                if not ok:
                    print("    roteiro nao terminou; rodada descartada", flush=True)
                    s.stop(lc)
                    continue
                box = {}
                s.sf_poller(a.secs, box)   # bloqueia pela janela inteira
                time.sleep(2)
                text = open(log, encoding="utf-8", errors="replace").read()
                f = sw.fps_summary(sw.parse_fps_log(text)[:a.secs])
                sf = sw.sf_summary(box.get("sf_frames", []))
                s.stop(lc)
                if not f:
                    print("    sem dados de fps", flush=True)
                    continue
                row = {"media": f["media"], "p10": f["p10"], "draws": f["draws_quadro"], "sf": sf["fps_media"] if sf else 0.0}
                res[v].append(row)
                print(f"    media {row['media']:.1f} p10 {row['p10']:.1f} SF {row['sf']:.1f} draws/quadro {row['draws']:.0f}", flush=True)
    finally:
        sw.adb("shell", f"cat > {sw.GAME_DIR}/re5_env.txt", inp=s.old_env or "")
        sw.adb("shell", f"am force-stop {sw.PKG}")
        done = {v: summarize(x) for v, x in res.items() if x}
        base = done.get("")
        lines.append("| variante | media | espalhamento | p10 | SF fps | draws/quadro | rodadas | vs base |\n|---|---|---|---|---|---|---|---|")
        for v, x in sorted(done.items(), key=lambda kv: -kv[1]["media"]):
            d = f"{x['media'] - base['media']:+.1f}" if base and v else "-"
            lines.append(f"| {v or 'base'} | {x['media']:.1f} | {x['spread']:.1f} | {x['p10']:.1f} | {x['sf']:.1f} | {x['draws']:.0f} | {x['n']} | {d} |")
        lines.append("\nDiferenca menor que o espalhamento (ou draws/quadro muito diferente da base) = ruido ou trecho diferente.")
        open(os.path.join(a.out, "AB.md"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
        print("\n".join(lines))
        print(f"[*] re5_env.txt restaurado; {os.path.join(a.out, 'AB.md')}")


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    main()
