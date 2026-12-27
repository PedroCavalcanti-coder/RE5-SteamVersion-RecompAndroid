#!/usr/bin/env python3
"""Um APK por otimização, para medir o ganho de cada uma em separado.

Todos saem do mesmo código; muda só o assets/re5_teste.txt (chaves lidas por GameActivity.applyTestVariant) e, na
versão "ordem" e na "tudo", a ligação com as funções quentes juntas (RE5_ANDROID_HOT_LAYOUT=ON).

    python scripts/variantes_android.py <libre5 sem ordem> <libre5 com ordem> <pasta de saída> <versionCode inicial> [nomes]

Os .so vêm do build, com símbolos; o script tira os símbolos.
"""
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GRUPOS = {
    "cena": ["RE5VK2_EAGER_BARRIER", "RE5VK2_CLEAR_PARK", "RE5VK2_UPLOAD_RO"],
    "gpu": ["RE5VK2_QUAD_COMPUTE", "RE5VK2_DS_DROP"],
    "threads": ["RE5_JOB_WAKE"],
    "chamadas": ["RE5_CPU_LOCAL", "RE5_THUNK_FAST"],
}
LIGADO = {"RE5_JOB_WAKE": "2"}
# nome -> (grupos ligados, funções quentes em ordem, descrição)
VARIANTES = {
    "A-base": ([], False, "nenhuma otimização nova"),
    "B-cena": (["cena"], False, "GPU: menos cortes na cena principal"),
    "C-efeitos": (["gpu"], False, "GPU: efeitos, brilho e reflexos por compute"),
    "D-threads": (["threads"], False, "CPU: acorda só as threads com trabalho"),
    "E-chamadas": (["chamadas"], False, "CPU: chamadas internas mais curtas"),
    "F-ordem": ([], True, "CPU: código mais usado junto na memória"),
    "G-tudo": (list(GRUPOS), True, "todas ligadas"),
    # A G dividida ao meio, para achar que metade ajuda e que metade atrapalha
    "H-gpu": (["cena", "gpu"], False, "só as mudanças de GPU da G (B + C)"),
    "I-cpu": (["threads", "chamadas"], True, "só as mudanças de CPU da G (D + E + F)"),
}


def texto(nome):
    grupos, ordem, desc = VARIANTES[nome]
    linhas = [f"# {nome}: {desc} (ordem do código: {'sim' if ordem else 'não'})"]
    for g, chaves in GRUPOS.items():
        linhas += [f"{k}={LIGADO.get(k, '1') if g in grupos else '0'}" for k in chaves]
    return "\n".join(linhas) + "\n"


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    sos = {False: Path(sys.argv[1]).resolve(), True: Path(sys.argv[2]).resolve()}
    saida, codigo = Path(sys.argv[3]).resolve(), int(sys.argv[4])
    nomes = sys.argv[5:] or list(VARIANTES)
    ndk = Path(os.environ["RE5_NDK"])
    strip = next((ndk / "toolchains/llvm/prebuilt").glob("*/bin/llvm-strip*"))
    app = ROOT / "android/app"
    asset, gradle = app / "src/main/assets/re5_teste.txt", app / "build.gradle"
    jni = app / "src/main/jniLibs/arm64-v8a/libre5.so"
    original = gradle.read_bytes()
    try:
        for nome in nomes:
            i = list(VARIANTES).index(nome)
            so = sos[VARIANTES[nome][1]]
            subprocess.run([str(strip), "--strip-all", "-o", str(jni), str(so)], check=True)
            asset.write_text(texto(nome), encoding="utf-8", newline="\n")
            g = re.sub(rb"versionCode \d+", b"versionCode %d" % (codigo + i), original)
            g = re.sub(rb"versionName '[^']*'", b"versionName '0.2.3-%s'" % nome.encode(), g)
            gradle.write_bytes(g)
            # Empacotar do zero: atualizar o APK anterior com outro libre5.so estoura os 4 GB do Gradle (OutOfMemoryError).
            for velho in ("intermediates/incremental/packageDebug", "outputs/apk/debug"):
                shutil.rmtree(app / "build" / velho, ignore_errors=True)
            exe = str(ROOT / "android" / ("gradlew.bat" if os.name == "nt" else "gradlew"))
            r = subprocess.run([exe, "--no-daemon", "-q", "--stacktrace", "assembleDebug"], cwd=ROOT / "android",
                               capture_output=True, text=True, errors="replace")
            if r.returncode:
                sys.exit("\n".join(l for l in (r.stdout + r.stderr).splitlines() if not l.startswith("\tat "))[-6000:])
            apk = saida / f"re5_0.2.3-{nome}.apk"
            shutil.copyfile(app / "build/outputs/apk/debug/app-debug.apk", apk)
            with zipfile.ZipFile(apk) as z:
                if z.read("assets/re5_teste.txt").decode() != texto(nome):
                    sys.exit(f"{apk}: re5_teste.txt errado")
                if z.read("lib/arm64-v8a/libre5.so") != jni.read_bytes():
                    sys.exit(f"{apk}: libre5.so errado")
            subprocess.run([sys.executable, str(ROOT / "scripts/conferir_apk.py"), str(apk), "--so", str(so)], check=True)
            print(f"{nome}: versionCode {codigo + i}, {apk.name}", flush=True)
    finally:
        gradle.write_bytes(original)
        asset.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
