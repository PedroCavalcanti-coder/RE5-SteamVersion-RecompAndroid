#!/usr/bin/env python3
"""Monta o APK que vai para os jogadores: sem o executável do jogo e sem código traduzido.

    python scripts/apk_publico.py <saida.apk>

Nas versões de teste o re5dx9.clean.exe e o libre5.so ficam nas pastas do app. Aqui eles saem do caminho durante o
Gradle e voltam no fim, dê certo ou não. Antes de montar, confere que o compilador do celular (builder_tools.zip)
é desta versão; depois, o APK inteiro (conferir_apk.py --publico).
"""
import json
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "android/app"
FORA = [APP / "src/main/assets/re5dx9.clean.exe", APP / "src/main/assets/re5_teste.txt",
        APP / "src/main/jniLibs/arm64-v8a/libre5.so"]
TOOLS = ROOT / "work/android-compiler/assets/builder_tools.zip"


def ferramentas_ok(path, versao):
    """Lista do que falta para o jogador compilar esta versão com as correções dentro."""
    ruim = []
    with zipfile.ZipFile(path) as z:
        nomes = set(z.namelist())
        for n in ("config/wraps.txt", "sdk/catalog_seeds.txt", "sdk/catalog_dead.txt", "sdk/catalog_switches.json", "sdk/code_pages.json", "sdk/sdk.json", "scripts/pc_builder.py"):
            if n not in nomes:
                ruim.append("falta " + n)
        if ruim:
            return ruim
        m = re.search(r'PACK_RELEASE = "([^"]+)"', z.read("scripts/pc_builder.py").decode())
        if not m or m[1] != versao:
            ruim.append(f"pc_builder.py é da versão {m and m[1]}, o app é a {versao}")
        if "dirty" in json.loads(z.read("sdk/sdk.json")).get("commit", "dirty"):
            ruim.append("SDK feito de código não commitado")
        sementes = z.read("sdk/catalog_seeds.txt").decode().upper()
        with open(ROOT / "config/correcoes.json", encoding="utf-8") as f:
            for c in json.load(f)["correcoes"]:
                ruim += [f"{c['id']}: semente {s} fora do SDK" for s in c.get("sementes", []) if s.upper() not in sementes]
        ruim += ["arquivo do jogo: " + n for n in nomes if n.lower().endswith("re5dx9.clean.exe")]
    return ruim


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    saida = Path(sys.argv[1]).resolve()
    versao = re.search(r"versionName '([^']+)'", (APP / "build.gradle").read_text(encoding="utf-8"))[1]
    ruim = ferramentas_ok(TOOLS, versao)
    if ruim:
        sys.exit("[!] " + "\n[!] ".join(ruim))
    movidos = []
    try:
        for f in FORA:
            if f.exists():
                g = ROOT / "work" / ("_fora_" + f.name)
                os.replace(f, g)
                movidos.append((g, f))
        for velho in ("intermediates/incremental/packageDebug", "outputs/apk/debug"):
            shutil.rmtree(APP / "build" / velho, ignore_errors=True)
        exe = str(ROOT / "android" / ("gradlew.bat" if os.name == "nt" else "gradlew"))
        r = subprocess.run([exe, "--no-daemon", "-q", "assembleDebug"], cwd=ROOT / "android", capture_output=True, text=True,
                           errors="replace")
        if r.returncode:
            sys.exit((r.stdout + r.stderr)[-5000:])
        shutil.copyfile(APP / "build/outputs/apk/debug/app-debug.apk", saida)
    finally:
        for g, f in movidos:
            os.replace(g, f)
    subprocess.run([sys.executable, str(ROOT / "scripts/conferir_apk.py"), str(saida), "--publico"], check=True)
    print(f"{saida.name}: versão {versao}, {saida.stat().st_size / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
