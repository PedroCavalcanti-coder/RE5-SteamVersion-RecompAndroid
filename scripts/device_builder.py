#!/usr/bin/env python3
"""Gera o código do jogo NO CELULAR, a partir do re5dx9.clean.exe do jogador.

Chamado pelo BuildService do app com o Python do APK (libre5py.so). É o mesmo caminho do
builder do PC (pc_builder.translate: catálogo, lift, compilação, ligação), com o clang e o lld
que vêm no APK. No fim deixa na pasta do jogo o mesmo que o pacote do PC deixa:

    <jogo>/re5dx9.clean.exe
    <jogo>/re5pack/manifest.json
    <jogo>/re5pack/libre5.so

e o PackManager do app faz o resto (confere, copia para a área interna e carrega).

    libre5py.so device_builder.py --tools T --bin B --exe X --game G --work W [--jobs N] [--resume]

T: ferramentas extraídas de builder_tools.zip (sdk/, sysroot/, clang/, scripts/, ...).
B: pasta com os atalhos clang e ld.lld (o app os cria apontando para os lib*.so do APK).
Saída para o app, uma por linha:  "@@ <etapa> <fração>"  (progresso), "@@ok <caminho>" (fim),
"@@erro <mensagem>" (falha esperada). O resto é log.
"""
import argparse
import glob
import hashlib
import json
import os
import shutil
import sys
import time

import pc_builder as pb
import re5common as rc

TOOLS_FORMAT = 1
NEED_WORK = 4 * 2 ** 30


def device_sdk(tools, bin_dir):
    """O sdk.json do APK, com o compilador e o ligador deste aparelho."""
    tools, bin_dir = os.path.abspath(tools), os.path.abspath(bin_dir)   # o compilador roda em outra pasta
    sdk = pb.load_sdk(os.path.join(tools, "sdk"))
    res = os.path.join(tools, "clang", "lib", "clang", "18")
    ext = ".exe" if os.name == "nt" else ""       # no Windows só para testar o caminho inteiro
    sdk["toolchain"] = {"cc": os.path.join(bin_dir, "clang" + ext), "sysroot": os.path.join(tools, "sysroot"),
                        "strip": "", "clang_version": "18"}
    sdk["cc_flags"] = [f"-resource-dir={res}", *sdk["cc_flags"]]
    sdk["link"] = [f"-resource-dir={res}", f"--ld-path={os.path.join(bin_dir, 'ld.lld' + ext)}", *sdk["link"]]
    return sdk


def say(tag, *rest):
    print("@@" + tag + (" " + " ".join(str(r) for r in rest) if rest else ""), flush=True)


def write_pack(game, exe, info, so_file, sdk):
    """Grava re5pack/ na pasta do jogo, no mesmo formato do zip do código do PC."""
    pack = os.path.join(game, pb.PACK_DIR)
    os.makedirs(pack, exist_ok=True)
    old = os.path.join(pack, "manifest.json")
    dst_exe = os.path.join(game, pb.CLEAN_EXE)
    if os.path.abspath(exe) != os.path.abspath(dst_exe):
        shutil.copyfile(exe, dst_exe + ".part")
        os.replace(dst_exe + ".part", dst_exe)
    lib = os.path.join(pack, "libre5.so")
    shutil.copyfile(so_file, lib + ".part")
    os.replace(lib + ".part", lib)
    manifest = {
        "format": pb.PACK_FORMAT,
        "abi": pb.PACK_ABI,
        "release": pb.PACK_RELEASE,
        "created": time.strftime("%Y-%m-%dT%H:%M:%S"),
        "origin": "celular",
        "target": sdk["target"],
        "exe": pb.CLEAN_EXE,
        "exe_sha256": info["sha256"],
        "exe_known_build": info["known"],
        "lib": f"{pb.PACK_DIR}/libre5.so",
        "lib_sha256": rc.sha256_file(lib),
        "lib_size": os.path.getsize(lib),
        "sdk_version": sdk["sdk_version"],
    }
    with open(old + ".part", "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    os.replace(old + ".part", old)
    return manifest


def work_key(exe_sha):
    """A pasta de trabalho só é retomada para o mesmo executável e a mesma versão do port."""
    return hashlib.sha256(f"{pb.PACK_RELEASE}:{exe_sha}".encode()).hexdigest()[:12]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tools", required=True)
    ap.add_argument("--bin", required=True)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--game", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--resume", action="store_true")
    ap.add_argument("--check", action="store_true", help="só confere ferramentas e executável")
    a = ap.parse_args()
    for st in (sys.stdout, sys.stderr):      # o app lê a saída em UTF-8, linha a linha
        try:
            st.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
        except (AttributeError, ValueError):
            pass
    t0 = time.time()
    try:
        sdk = device_sdk(a.tools, a.bin)
        bad = [f"{n}: {d}" for n, ok_, d in pb.check_sdk_meta(sdk) if not ok_]
        if bad:
            raise pb.BuilderError("as ferramentas do app não estão inteiras: " + "; ".join(bad))
        say("etapa", "conferir", 0)
        info = pb.validate_exe(a.exe, pb.load_ref_pages(sdk))
        if info["warning"]:
            print("[aviso] " + info["warning"], flush=True)
        print(f"Executável: {info['build']} (SHA-256 {info['sha256'][:16]}...)", flush=True)
        if a.check:
            say("ok", "conferido")
            return 0
        w = os.path.join(a.work, "re5-builder-" + work_key(info["sha256"]))
        if not a.resume and os.path.isdir(w):
            pb.remove_work_dir(w, a.game)
        for old in glob.glob(os.path.join(glob.escape(a.work), "re5-builder-*")):   # de outra versão ou executável: não se retoma
            if os.path.abspath(old) != os.path.abspath(w):
                pb.remove_work_dir(old, a.game)
        w = pb.make_work_dir(w, a.game)
        if shutil.disk_usage(w).free < NEED_WORK and not a.resume:
            raise pb.BuilderError(f"falta espaço: a geração precisa de uns {NEED_WORK / 2**30:.0f} GB livres "
                                  f"(há {shutil.disk_usage(w).free / 2**30:.1f} GB).")
        run = pb.Runner(lambda s: print(s, flush=True))
        so = pb.translate(info, sdk, w, run, progress=lambda st, fr: say("etapa", st, f"{fr:.4f}"),
                          jobs=a.jobs, resume=a.resume, cache_dir=os.path.join(a.work, "cache"))
        say("etapa", "instalar", 0)
        m = write_pack(a.game, a.exe, info, so, sdk)
        say("etapa", "limpar", 0)
        pb.remove_work_dir(w, a.game)
        print(f"Pronto em {(time.time() - t0) / 60:.1f} min: libre5.so de {m['lib_size'] / 2**20:.1f} MB.",
              flush=True)
        say("ok", os.path.join(a.game, m["lib"]))
        return 0
    except pb.BuilderError as e:
        say("erro", str(e).replace("\n", " | "))
        return 2


if __name__ == "__main__":
    sys.exit(main())
