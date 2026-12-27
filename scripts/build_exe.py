#!/usr/bin/env python3
"""Gera o RE5Builder.exe (PyInstaller, pasta única) com a janela e o tradutor dentro.

    python scripts/build_exe.py [--sdk build/sdk-out/android-arm64] [--out dist]

O .exe leva o Python, o capstone/pefile e só os 3 módulos do tradutor que o pipeline usa
(disasm32, lift32_cpu, pe_analyze). Ferramentas de DRM do pcrecomp NÃO entram. O SDK
(runtime pré-compilado + compilador, ~390 MB) vai numa pasta sdk/ ao lado do .exe.
"""
import argparse
import ast
import os
import shutil
import subprocess
import sys

import re5common as rc

PCRECOMP_MODULES = ("tools/disasm/disasm32.py", "tools/lift/lift32_cpu.py", "tools/pe/pe_analyze.py")
# Arquivo que o lifter lê em tempo de execução (flags que cada helper lê, de onde sai a análise de flags
# mortas). Sem ele o lifter NÃO falha: desliga a análise em silêncio e gera código mais lento.
PCRECOMP_DATA = ("runtime/recomp32_cpu/cpu.h",)
SCRIPT_FILES = ("scripts/run_lift.py",)          # rodados por --script (dados, não importados)
CONFIG_GLOBS = (".txt", ".json", ".toml")      # toda a config/ que o lifter lê (overrides, exclude, tracepoints, hot_functions...)
LICENSE_FILES = ("LICENSE", "NOTICE", "LICENSES")
HIDDEN_EXTRA = ("capstone", "capstone.x86", "pefile")


def imports_of(path):
    names = set()
    for node in ast.walk(ast.parse(open(path, encoding="utf-8").read())):
        if isinstance(node, ast.Import):
            names.update(a.name.split(".")[0] for a in node.names)
        elif isinstance(node, ast.ImportFrom) and node.module and node.level == 0:
            names.add(node.module.split(".")[0])
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sdk", help="pasta do SDK a copiar para dist/RE5Builder/sdk/<alvo>")
    ap.add_argument("--out", default=os.path.join(rc.REPO, "dist"))
    ap.add_argument("--zip", metavar="VERSAO", help="também gera release/RE5Builder_<VERSAO>_windows-x64.zip (anexo do release)")
    a = ap.parse_args()
    pc = os.path.join(rc.REPO, "tools", "pcrecomp")
    files = [os.path.join(pc, m) for m in PCRECOMP_MODULES] + [os.path.join(rc.REPO, f) for f in SCRIPT_FILES]
    for f in files:
        if not os.path.isfile(f):
            sys.exit(f"[!] {f} não existe")
    # Módulos importados pelos arquivos que o PyInstaller não analisa (rodam como dados).
    local = {"re5common", "recon", "pe_analyze", "disasm32", "lift32_cpu"}
    hidden = sorted(n for f in files for n in imports_of(f)
                    if n not in local and (n in sys.stdlib_module_names)) + list(HIDDEN_EXTRA)
    work = os.path.join(a.out, "_work")
    os.makedirs(work, exist_ok=True)
    datas = []
    for m in PCRECOMP_MODULES:
        datas.append((os.path.join(pc, m), os.path.dirname("tools/pcrecomp/" + m)))
    for f in PCRECOMP_DATA:
        datas.append((os.path.join(pc, f), os.path.dirname("tools/pcrecomp/" + f)))
    for f in SCRIPT_FILES:
        datas.append((os.path.join(rc.REPO, f), "scripts"))
    datas.append((os.path.join(rc.REPO, "THIRD_PARTY_NOTICES.txt"), "."))
    cfg_dir = os.path.join(rc.REPO, "config")
    for name in sorted(os.listdir(cfg_dir)):
        if name.endswith(CONFIG_GLOBS) and name not in ("catalog_seeds.txt", "catalog_dead.txt", "catalog_switches.json") and os.path.isfile(os.path.join(cfg_dir, name)):
            datas.append((os.path.join(cfg_dir, name), "config"))
    for lic in LICENSE_FILES:
        p = os.path.join(pc, lic)
        if os.path.isfile(p):
            datas.append((p, "tools/pcrecomp"))
        elif os.path.isdir(p):
            datas.append((p, "tools/pcrecomp/" + lic))
    spec = f"""# gerado por scripts/build_exe.py
paths = [{os.path.join(rc.REPO, "scripts")!r}]
datas = {datas!r}
hidden = {sorted(set(hidden))!r}
def analysis(script):
    return Analysis([script], pathex=paths, datas=datas, hiddenimports=hidden, noarchive=False)
gui = analysis({os.path.join(rc.REPO, "scripts", "pc_launcher.py")!r})
cli = analysis({os.path.join(rc.REPO, "scripts", "pc_pipeline.py")!r})
MERGE((gui, 'RE5Builder', 'RE5Builder'), (cli, 're5-pipeline', 're5-pipeline'))
exe_gui = EXE(PYZ(gui.pure), gui.scripts, [], exclude_binaries=True, name='RE5Builder', console=False)
exe_cli = EXE(PYZ(cli.pure), cli.scripts, [], exclude_binaries=True, name='re5-pipeline', console=True)
COLLECT(exe_gui, gui.binaries, gui.datas, exe_cli, cli.binaries, cli.datas, name='RE5Builder')
"""
    spec_path = os.path.join(work, "RE5Builder.spec")
    with open(spec_path, "w", encoding="utf-8") as f:
        f.write(spec)
    cmd = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--distpath", a.out,
           "--workpath", os.path.join(work, "build"), spec_path]
    print("[*] PyInstaller...")
    subprocess.run(cmd, check=True)
    dist = os.path.join(a.out, "RE5Builder")
    if a.sdk:
        meta = os.path.join(a.sdk, "sdk.json")
        if not os.path.isfile(meta):
            sys.exit(f"[!] {a.sdk} não é um SDK")
        import json
        target = json.load(open(meta, encoding="utf-8"))["target"]
        dst = os.path.join(dist, "sdk", target)
        if os.path.isdir(dst):
            shutil.rmtree(dst)
        shutil.copytree(a.sdk, dst)
        print(f"[*] SDK copiado para {dst}")
    shutil.copy2(os.path.join(rc.REPO, "THIRD_PARTY_NOTICES.txt"), os.path.join(dist, "THIRD_PARTY_NOTICES.txt"))
    # RecompLauncher: o recomplauncher.json vai no TOPO do pacote, ao lado do programa (só o arquivo do release conta)
    shutil.copy2(os.path.join(rc.REPO, "recomplauncher.json"), os.path.join(dist, "recomplauncher.json"))
    leia = os.path.join(rc.REPO, "scripts", "release", "LEIA-ME.txt")
    if os.path.isfile(leia):
        shutil.copy2(leia, os.path.join(dist, "LEIA-ME.txt"))
    shutil.rmtree(os.path.join(a.out, "_work"), ignore_errors=True)
    if a.zip:
        import zipfile
        rel = os.path.join(rc.REPO, "release")
        os.makedirs(rel, exist_ok=True)
        zpath = os.path.join(rel, f"RE5Builder_{a.zip}_windows-x64.zip")
        with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as z:
            for r, _d, fs in os.walk(dist):
                for n in fs:
                    p = os.path.join(r, n)
                    z.write(p, os.path.join("RE5Builder", os.path.relpath(p, dist)))
        print(f"[*] {zpath}  ({os.path.getsize(zpath) / 1e6:.0f} MB)")
    total = sum(os.path.getsize(os.path.join(r, n)) for r, _d, fs in os.walk(dist) for n in fs)
    print(f"[*] {os.path.join(dist, 'RE5Builder.exe')}  ({total / 1e6:.0f} MB no total)")


if __name__ == "__main__":
    main()
