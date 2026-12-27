#!/usr/bin/env python3
"""Monta o SDK pré-compilado que o builder do jogador usa.

    # Android (NDK r27 do Unity, o mesmo do APK):
    cmake -S . -B build/sdk-android -G Ninja -DCMAKE_TOOLCHAIN_FILE=<NDK>/build/cmake/android.toolchain.cmake \\
          -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DCMAKE_BUILD_TYPE=RelWithDebInfo \\
          -DRE5_GENERATED_DIR=<pasta vazia> -DRE5_BUILD_TESTS=OFF
    cmake --build build/sdk-android
    python scripts/make_sdk.py --target android-arm64 --build-dir build/sdk-android \\
          --toolchain <NDK>/toolchains/llvm/prebuilt/windows-x86_64 --out sdk/android-arm64

O SDK tem tudo que NÃO deriva do jogo (runtime, SDL2, FFmpeg, ponte D3D9, main do host,
headers, DXVK e o subconjunto do compilador) já pronto. No PC do jogador só o código traduzido
do jogo é compilado e ligado a isto. A linha de compilar e a de ligar saem do próprio CMake
(compile_commands.json e `ninja -t commands`), então não há uma segunda cópia para ficar velha.

Layout: sdk.json  lib/*.a  host/main.o  include/<n>/...  toolchain/...  dxvk/<ver>/d3d9.dll  bin/*.dll
"""
import argparse
import json
import os
import re
import shlex
import shutil
import subprocess
import sys

import re5common as rc

SDK_VERSION = 2
GAME_SLOT = "{GAME_OBJECTS}"
OUT_SLOT = "{OUTPUT}"
SDK_SLOT = "{SDK}"                # raiz do SDK no PC do jogador
SYSROOT_SLOT = "{SYSROOT}"
CC_SLOT = "{CC}"


def norm(p):
    return os.path.normcase(os.path.normpath(p)).replace("\\", "/")


def load_compile_command(build_dir, name_suffix):
    with open(os.path.join(build_dir, "compile_commands.json"), encoding="utf-8") as f:
        for e in json.load(f):
            if e["file"].replace("\\", "/").endswith(name_suffix):
                return e["command"]
    sys.exit(f"[!] {name_suffix} não está em compile_commands.json de {build_dir}")


_TOK = re.compile(r'(?:[^\s"]|"[^"]*")+')


def tokens(cmd):
    """Divide a linha de comando respeitando aspas em qualquer posição (caminho com espaço)."""
    return [t.replace('"', "") for t in _TOK.findall(cmd)]


def split_compile(cmd):
    """(compilador, flags, includes) de uma linha de compilação do CMake."""
    t = tokens(cmd)
    cc, flags, incs = t[0], [], []
    i = 1
    while i < len(t):
        a = t[i]
        if a.startswith("-I"):
            incs.append(a[2:])
        elif a in ("-o", "-MF", "-MT", "-MQ"):
            i += 1
        elif a in ("-c", "-MD", "-MMD") or not a.startswith("-"):
            pass
        else:
            flags.append(a)
        i += 1
    return cc, flags, incs


def link_command(build_dir, output):
    """A linha de ligação do alvo `output`, como o CMake a montou."""
    out = subprocess.run(["ninja", "-C", build_dir, "-t", "commands", output],
                         capture_output=True, text=True, check=True).stdout.strip().splitlines()
    line = out[-1]
    m = re.match(r'^\S*cmd(?:\.exe)?"? /C "(.*)"$', line, re.I)
    if m:
        line = next(s for s in m.group(1).split(" && ") if f"-o {output}" in s)
    return tokens(line)


def copy_includes(dirs, out):
    rel = []
    for n, d in enumerate(dirs):
        if not os.path.isdir(d):
            continue
        dst = os.path.join(out, "include", str(n))
        for root, _dirs, files in os.walk(d):
            for fn in files:
                if fn.endswith((".h", ".inc", ".hpp")):
                    s = os.path.join(root, fn)
                    t = os.path.join(dst, os.path.relpath(s, d))
                    os.makedirs(os.path.dirname(t), exist_ok=True)
                    shutil.copy2(s, t)
        rel.append(f"include/{n}")
    return rel


def copy_ndk_subset(tc, out):
    """Só o que compilar C e ligar um .so arm64 precisa: clang, lld, headers do compilador,
    runtime de compilador do arm64 e o sysroot arm64 (bionic + libc++ estático)."""
    dst = os.path.join(out, "toolchain")
    ext = ".exe" if os.name == "nt" else ""
    for b in ("clang", "ld.lld", "llvm-strip", "llvm-ar"):
        s = os.path.join(tc, "bin", b + ext)
        if os.path.isfile(s):
            os.makedirs(os.path.join(dst, "bin"), exist_ok=True)
            shutil.copy2(s, os.path.join(dst, "bin", b + ext))
    for dll in os.listdir(os.path.join(tc, "bin")):       # DLLs de que o clang depende (libwinpthread etc.)
        if dll.lower().endswith(".dll") and dll.lower().startswith(("libwinpthread", "libxml2", "libc++", "libunwind")):
            shutil.copy2(os.path.join(tc, "bin", dll), os.path.join(dst, "bin", dll))
    clang_lib = os.path.join(tc, "lib", "clang")
    ver = sorted(os.listdir(clang_lib))[-1]
    shutil.copytree(os.path.join(clang_lib, ver, "include"), os.path.join(dst, "lib", "clang", ver, "include"))
    rt = os.path.join(clang_lib, ver, "lib", "linux")
    os.makedirs(os.path.join(dst, "lib", "clang", ver, "lib", "linux"), exist_ok=True)
    for f in os.listdir(rt):
        s_ = os.path.join(rt, f)
        d_ = os.path.join(dst, "lib", "clang", ver, "lib", "linux", f)
        if "aarch64" in f and os.path.isfile(s_):
            shutil.copy2(s_, d_)
        elif f == "aarch64" and os.path.isdir(s_):
            shutil.copytree(s_, d_, dirs_exist_ok=True)
    sr = os.path.join(tc, "sysroot")
    shutil.copytree(os.path.join(sr, "usr", "include"), os.path.join(dst, "sysroot", "usr", "include"),
                    ignore=shutil.ignore_patterns("*-linux-android*") if False else None)
    os.makedirs(os.path.join(dst, "sysroot", "usr", "lib"), exist_ok=True)
    shutil.copytree(os.path.join(sr, "usr", "lib", "aarch64-linux-android"),
                    os.path.join(dst, "sysroot", "usr", "lib", "aarch64-linux-android"))
    for lic in ("NOTICE", "MODULE_LICENSE_APACHE2"):
        if os.path.isfile(os.path.join(tc, lic)):
            shutil.copy2(os.path.join(tc, lic), os.path.join(dst, lic))
    return ver


def build_is_current(ninja_dry_run_output):
    """A saída de `cmake --build <dir> -- -n` (simulação do Ninja) diz que não há nada a refazer?"""
    return "no work to do" in ninja_dry_run_output


def check_build_current(bd):
    """O SDK copia as bibliotecas do build sem recompilar. Em 12/2026 o SDK do RE5Builder (e o da release 0.2)
    saiu com o runtime de 26/11 porque o build não foi refeito antes: faltavam as correções de dias (o fim de
    capítulo abortava no ISteamUserStats011::#15). Agora: build atrasado em relação ao código = recusa."""
    r = subprocess.run(["cmake", "--build", bd, "--", "-n"], capture_output=True, text=True, errors="replace")
    if r.returncode != 0 or not build_is_current(r.stdout + r.stderr):
        pend = [ln for ln in r.stdout.splitlines() if ln.startswith("[")]
        sys.exit(f"[!] o build {bd} está atrasado em relação ao código ({len(pend)} passos por refazer, ex.: "
                 f"{pend[0] if pend else r.stderr.strip()[:200]}). Rode `cmake --build {bd}` antes, ou use --allow-stale.")


def git_commit():
    r = subprocess.run(["git", "-C", rc.REPO, "describe", "--always", "--dirty"], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else ""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--target", required=True, choices=["android-arm64", "windows-x64"])
    ap.add_argument("--build-dir", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--toolchain", help="raiz do toolchain LLVM a incluir (NDK prebuilt/windows-x86_64)")
    ap.add_argument("--dxvk-dir", default=os.path.join(rc.REPO, "build", "dxvk"))
    ap.add_argument("--seeds", default=os.path.join(rc.REPO, "config", "catalog_seeds.txt"))
    ap.add_argument("--exe", default=os.path.join(rc.REPO, "bin_input", "re5dx9.clean.exe"),
                    help="executável de referência: só os hashes por página do código vão para o SDK")
    ap.add_argument("--allow-stale", action="store_true", help="aceita build atrasado em relação ao código (não use em release)")
    a = ap.parse_args()
    bd = os.path.abspath(a.build_dir)
    if not a.allow_stale:
        check_build_current(bd)
    android = a.target.startswith("android")
    output = "libre5.so" if android else "re5.exe"

    cc, flags, incs = split_compile(load_compile_command(bd, "re5_generated_stub.c"))
    link = link_command(bd, output)

    if os.path.isdir(a.out):
        shutil.rmtree(a.out)
    for sub in ("lib", "host"):
        os.makedirs(os.path.join(a.out, sub))

    # Linha de ligação: nada de caminho absoluto do computador do desenvolvedor.
    sysroot = next((t.split("=", 1)[1] for t in link if t.startswith("--sysroot=")), None)
    gen_lib = norm(os.path.join(bd, "generated", "libre5_generated.a"))
    seen, tpl = {}, []
    hd = os.path.join(bd, "CMakeFiles", "re5.dir", "runtime", "src", "host")
    host_obj = next((os.path.join(hd, n) for n in ("main.c.obj", "main.c.o") if os.path.isfile(os.path.join(hd, n))),
                    os.path.join(hd, "main.c.o"))

    def lib_ref(p):
        p = p if os.path.isabs(p) else os.path.join(bd, p)
        if norm(p) == gen_lib:
            return GAME_SLOT
        if p not in seen:
            if not os.path.isfile(p):
                sys.exit(f"[!] {p} não existe: compile o build antes.")
            shutil.copy2(p, os.path.join(a.out, "lib", os.path.basename(p)))
            seen[p] = os.path.basename(p)
        return f"{SDK_SLOT}/lib/{seen[p]}"

    skip = False
    for t in link[1:]:
        if skip:
            skip = False
            continue
        if t in ("-o", "-Xlinker"):          # -o: o builder dá a saída; -Xlinker: só o dependency-file
            skip = True
            continue
        if t == "-g":
            continue
        m = re.match(r"^(-Wl,--whole-archive,)(.+\.a)(,--no-whole-archive)$", t)
        if m:
            tpl.append(m.group(1) + lib_ref(m.group(2)).replace(GAME_SLOT, GAME_SLOT) + m.group(3))
        elif t.endswith(".a"):
            tpl.append(lib_ref(t))
        elif t.endswith(("main.c.obj", "main.c.o")):
            tpl.append(f"{SDK_SLOT}/host/main.o")
        elif t.startswith("--sysroot="):
            tpl.append(f"--sysroot={SYSROOT_SLOT}")
        elif sysroot and sysroot in t:
            tpl.append(t.replace(sysroot, SYSROOT_SLOT))
        else:
            tpl.append(t)
    if GAME_SLOT not in " ".join(tpl):
        sys.exit("[!] a biblioteca do jogo não está na linha de ligação: o build não é do alvo esperado.")
    if not os.path.isfile(host_obj):
        sys.exit(f"[!] {host_obj} não existe.")
    shutil.copy2(host_obj, os.path.join(a.out, "host", "main.o"))

    cflags = [f for f in flags if f != "-g"]
    cflags = [f.replace(sysroot, SYSROOT_SLOT) if sysroot and sysroot in f else f for f in cflags]
    cflags = [f"--sysroot={SYSROOT_SLOT}" if f.startswith("--sysroot=") else f for f in cflags]
    inc_rel = copy_includes(incs, a.out)

    meta = {"sdk_version": SDK_VERSION, "target": a.target, "cc": os.path.basename(cc),
            "cc_flags": cflags, "include": inc_rel, "link": tpl, "output": output,
            "runtime_dlls": [], "dxvk": [], "commit": git_commit()}

    if a.toolchain:
        ver = copy_ndk_subset(a.toolchain, a.out)
        ext = ".exe" if os.name == "nt" else ""
        meta["toolchain"] = {"cc": f"toolchain/bin/clang{ext}", "sysroot": "toolchain/sysroot",
                             "strip": f"toolchain/bin/llvm-strip{ext}", "clang_version": ver}
        meta["link"] = [t for t in meta["link"]]
    if not android:
        for ver in sorted(os.listdir(a.dxvk_dir)) if os.path.isdir(a.dxvk_dir) else []:
            s = os.path.join(a.dxvk_dir, ver, "d3d9.dll")
            if os.path.isfile(s):
                os.makedirs(os.path.join(a.out, "dxvk", ver), exist_ok=True)
                shutil.copy2(s, os.path.join(a.out, "dxvk", ver, "d3d9.dll"))
                meta["dxvk"].append(f"dxvk/{ver}/d3d9.dll")
    notices = os.path.join(rc.REPO, "THIRD_PARTY_NOTICES.txt")
    if os.path.isfile(notices):
        shutil.copy2(notices, os.path.join(a.out, "THIRD_PARTY_NOTICES.txt"))
    if android and not os.path.isfile(a.seeds):   # sem ela o jogador compila sem funções que o jogo chama (capítulo 2-1)
        sys.exit(f"[!] {a.seeds} não existe: passe --seeds com o catalog_seeds.txt.")
    if os.path.isfile(a.seeds):
        shutil.copy2(a.seeds, os.path.join(a.out, "catalog_seeds.txt"))
        meta["catalog_seeds"] = "catalog_seeds.txt"
    # andam juntas: o catálogo enxuto conta com as tabelas de desvio exatas (scripts/conferir_codigo.py prova)
    for key, name in (("catalog_dead", "catalog_dead.txt"), ("catalog_switches", "catalog_switches.json")):
        p = os.path.join(os.path.dirname(a.seeds), name)
        if os.path.isfile(p):
            shutil.copy2(p, os.path.join(a.out, name))
            meta[key] = name
        elif android:
            sys.exit(f"[!] {p} não existe: sem ele o código do jogador não é o que foi testado.")
    if os.path.isfile(a.exe):
        import code_identity
        with open(os.path.join(a.out, "code_pages.json"), "w", encoding="utf-8") as f:
            json.dump(code_identity.page_hashes(a.exe), f)
        meta["code_pages"] = "code_pages.json"

    with open(os.path.join(a.out, "sdk.json"), "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=2)
    total = sum(os.path.getsize(os.path.join(r, n)) for r, _d, fs in os.walk(a.out) for n in fs)
    print(f"[*] SDK {a.target} em {a.out}: {len(tpl)} itens de ligação, {len(inc_rel)} dirs de include, "
          f"{total / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
