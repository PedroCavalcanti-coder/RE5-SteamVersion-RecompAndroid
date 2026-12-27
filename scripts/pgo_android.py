#!/usr/bin/env python3
"""PGO do Clang no Android: puxa o perfil gravado no aparelho, junta e confere.

O passo a passo inteiro (o build padrão não muda em nada):

  1. build de treino, em pasta própria:
       cmake -S . -B build/android-pgo-gen <as mesmas opções do build normal> -DRE5_PGO=gen
       ninja -C build/android-pgo-gen re5
     Vira um APK de treino como outro qualquer. É lento (conta cada trecho que roda): não serve para medir fps.
  2. treino no aparelho: jogar normalmente o benchmark variável inteiro e uns minutos de jogo. O log diz
     "BUILD DE TREINO do PGO" e, a cada 30 s, "perfil gravado". Esperar o último antes de fechar.
  3. python scripts/pgo_android.py puxar --serial <serial>     # files/pgo do app -> work/pgo
  4. python scripts/pgo_android.py juntar --ndk "<NDK r27>"    # -> work/pgo/re5.profdata, e confere
  5. build com o perfil:
       cmake -S . -B build/android-pgo <as mesmas opções> -DRE5_PGO=use -DRE5_PGO_FILE=<...>/work/pgo/re5.profdata
     O jogo escreve no log "compilado com o perfil <hash>": sem essa linha, o perfil não está em uso.

O perfil vale enquanto o código traduzido e o runtime forem os mesmos do treino: função que mudou fica sem perfil
(o Clang a ignora), e o `juntar` do NDK errado é recusado pelo formato.
"""
import argparse
import glob
import hashlib
import os
import re
import subprocess
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
PKG = "com.re5.recompiled"
REMOTE = "/sdcard/Android/data/%s/files/pgo" % PKG
OUT = os.path.join(ROOT, "work", "pgo")
MIN_FUNCS = 2000   # menos funções com contagem que isto: o treino não chegou ao jogo


def profdata_tool(ndk):
    """llvm-profdata do NDK (o mesmo LLVM do compilador: o formato do perfil muda de versão para versão)."""
    ndk = ndk or os.environ.get("ANDROID_NDK_HOME") or ""
    for f in glob.glob(os.path.join(ndk, "toolchains", "llvm", "prebuilt", "*", "bin", "llvm-profdata*")):
        return f
    sys.exit("não achei o llvm-profdata em %r: passe --ndk com a pasta do NDK r27" % ndk)


def pull(serial, out):
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ, MSYS_NO_PATHCONV="1")
    adb = ["adb"] + (["-s", serial] if serial else [])
    r = subprocess.run(adb + ["shell", "ls", REMOTE], capture_output=True, text=True, env=env)
    names = [n for n in r.stdout.split() if n.endswith(".profraw")]
    if not names:
        sys.exit("nenhum .profraw em %s: o app é o de treino (RE5_PGO=gen)? Jogou mais de 30 s?" % REMOTE)
    for n in names:
        subprocess.run(adb + ["pull", "%s/%s" % (REMOTE, n), os.path.join(out, n)], check=True, env=env)
    print("%d arquivo(s) em %s" % (len(names), out))


def summary(text):
    """Do `llvm-profdata show --all-functions --counts`: (funções, com contagem, maior contagem, [(contagem, nome)])."""
    funcs, name = [], None
    for line in text.splitlines():
        m = re.match(r"^  (\S.*):$", line)
        if m:
            name = m.group(1)
            continue
        m = re.match(r"^    Block counts: \[(.*)\]", line)
        if m and name:
            c = [int(x) for x in m.group(1).split(",") if x.strip()]
            funcs.append((max(c) if c else 0, name))
            name = None
    hot = sorted(funcs, reverse=True)
    return len(funcs), sum(1 for c, _ in funcs if c), hot[0][0] if hot else 0, hot


def merge(files, out, ndk):
    if not files:
        sys.exit("nenhum .profraw para juntar: rode antes `puxar`")
    tool = profdata_tool(ndk)
    part = out + ".part"
    r = subprocess.run([tool, "merge", "-o", part] + files, capture_output=True, text=True)
    if r.returncode:
        sys.exit("llvm-profdata recusou o perfil:\n" + r.stderr)
    if r.stderr.strip():
        print(r.stderr.strip())
    show = subprocess.run([tool, "show", "--all-functions", "--counts", part], capture_output=True, text=True,
                          errors="replace")
    total, ran, top, hot = summary(show.stdout)
    print("funções no perfil: %d; rodaram no treino: %d; maior contagem: %d" % (total, ran, top))
    for c, n in hot[:15]:
        print("  %14d  %s" % (c, n))
    if ran < MIN_FUNCS:
        os.remove(part)
        sys.exit("só %d funções rodaram: o treino não chegou ao jogo; %s não foi gravado" % (ran, out))
    os.replace(part, out)
    with open(out, "rb") as f:
        h = hashlib.sha256(f.read()).hexdigest()[:12]
    print("\nperfil: %s (%s)\ncompile com: -DRE5_PGO=use -DRE5_PGO_FILE=%s\nno log do jogo tem de aparecer: "
          "compilado com o perfil %s" % (out, h, out.replace("\\", "/"), h))
    return h


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("puxar", help="copia os .profraw do aparelho (adb)")
    p.add_argument("--serial")
    p.add_argument("--out", default=OUT)
    j = sub.add_parser("juntar", help="junta os .profraw num .profdata e confere")
    j.add_argument("arquivos", nargs="*", help="padrão: work/pgo/*.profraw")
    j.add_argument("--ndk")
    j.add_argument("--out", default=os.path.join(OUT, "re5.profdata"))
    a = ap.parse_args()
    if a.cmd == "puxar":
        pull(a.serial, a.out)
    else:
        merge(a.arquivos or sorted(glob.glob(os.path.join(OUT, "*.profraw"))), a.out, a.ndk)


if __name__ == "__main__":
    main()
