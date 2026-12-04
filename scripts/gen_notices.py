#!/usr/bin/env python3
"""Gera THIRD_PARTY_NOTICES.txt: avisos e textos das licenças dos componentes de terceiros.

    python scripts/gen_notices.py

Os textos vêm dos próprios arquivos de licença de cada componente (third_party/, Python e as
bibliotecas Python), então o arquivo não envelhece. Saída: raiz do repositório e assets do app
Android (tela de licenças). O build_exe.py e o make_sdk.py o copiam para o pacote do jogador.
"""
import importlib.metadata as md
import os
import sys

import re5common as rc

# (nome, versão/nota, licença, onde está no produto, arquivos de licença (relativos à raiz) ou callable)
COMPONENTS = [
    ("SDL2", "2.x", "zlib", "libre5.so (estático)", ["third_party/SDL2/LICENSE.txt"]),
    ("DXVK (d3d9)", "1.9.2b, 2.6.2, 3.1.1", "zlib", "libdxvk_d3d9*.so / d3d9.dll", ["third_party/dxvk/LICENSE"]),
    ("FAudio", "", "zlib", "libre5.so (estático)", ["third_party/FAudio/LICENSE"]),
    ("Dear ImGui", "", "MIT", "libre5.so (estático)", ["third_party/imgui/LICENSE.txt"]),
    ("sse2neon", "", "MIT", "libre5.so (cabeçalhos)", ["third_party/sse2neon/LICENSE"]),
    ("libadrenotools", "", "BSD 2-Clause", "libhook_impl.so, libmain_hook.so, libfile_redirect_hook.so, "
     "libgsl_alloc_hook.so, liblinkernsbypass", ["third_party/libadrenotools/LICENSE",
                                                  "third_party/libadrenotools/lib/linkernsbypass/LICENSE"]),
    ("AMD FidelityFX FSR 1.0 (EASU/RCAS, shaders adaptados)", "", "MIT", "libre5.so / re5.exe (renderizador vk2, SPIR-V embutido)",
     ["third_party/FidelityFX-FSR/LICENSE.txt"]),
    ("FFmpeg (libavformat, libavcodec, libavutil)", "", "LGPL 2.1 ou posterior", "libre5.so / re5.exe (estático)",
     ["third_party/FFmpeg/COPYING.LGPLv2.1"]),
]
PY_COMPONENTS = [("capstone", "BSD 3-Clause", "RE5Builder.exe (tradutor)"),
                 ("pefile", "MIT", "RE5Builder.exe (tradutor)")]

FFMPEG_NOTE = """FFmpeg: compilado só com as licenças LGPL (sem --enable-gpl nem --enable-nonfree; ver
scripts/build_ffmpeg.sh e scripts/build_ffmpeg_android.sh), bibliotecas estáticas e programas desligados. O código-fonte
corresponde ao diretório third_party/FFmpeg deste repositório. Para trocar o FFmpeg por outra versão compatível, substitua
as bibliotecas lib/libavformat.a, lib/libavcodec.a e lib/libavutil.a do SDK e ligue de novo: o SDK existe justamente para o
jogador poder ligar o jogo sozinho (scripts/make_sdk.py, scripts/pc_builder.py)."""

TOOLCHAIN_NOTE = """Compilador e bibliotecas do SDK: o SDK Android inclui o subconjunto do Android NDK r27 (clang/LLVM e lld sob Apache
License 2.0 com exceções do LLVM; bionic e libc++ do sysroot) necessário para ligar o jogo. Os avisos do NDK vão na pasta
toolchain/ do SDK (NOTICE)."""


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().strip()


def dist_license(name):
    d = md.distribution(name)
    for f in d.files or []:
        if "licen" in str(f).lower() or "copying" in str(f).lower():
            return read(str(d.locate_file(f)))
    return f"(texto de licença de {name} não encontrado na instalação)"


def build():
    out = ["AVISOS DE TERCEIROS / THIRD-PARTY NOTICES",
           "=" * 41, "",
           "RE5 Recompiled é um projeto de fãs, sem ligação com a Capcom, e não traz arquivos do jogo. "
           "Resident Evil é marca da Capcom.", "",
           "Este produto inclui os componentes abaixo, cada um sob a sua licença.", ""]
    for name, ver, lic, where, _files in COMPONENTS:
        out.append(f"- {name}{(' ' + ver) if ver else ''}: {lic}. Em: {where}")
    for name, lic, where in PY_COMPONENTS:
        out.append(f"- {name} {md.version(name)}: {lic}. Em: {where}")
    out.append("- Python (PSF License) e Tcl/Tk: no RE5Builder.exe (janela), empacotados com o PyInstaller.")
    out += ["", FFMPEG_NOTE, "", TOOLCHAIN_NOTE, ""]
    for name, _ver, lic, _where, files in COMPONENTS:
        for f in files:
            p = os.path.join(rc.REPO, f)
            out += ["", "-" * 78, f"{name} - {lic} ({f})", "-" * 78, "", read(p)]
    for name, lic, _where in PY_COMPONENTS:
        out += ["", "-" * 78, f"{name} - {lic}", "-" * 78, "", dist_license(name)]
    py = os.path.join(sys.base_prefix, "LICENSE.txt")
    if os.path.isfile(py):
        out += ["", "-" * 78, "Python - PSF License", "-" * 78, "", read(py)]
    return "\n".join(out) + "\n"


def main():
    text = build()
    for dst in (os.path.join(rc.REPO, "THIRD_PARTY_NOTICES.txt"),
                os.path.join(rc.REPO, "android", "app", "src", "main", "assets", "THIRD_PARTY_NOTICES.txt")):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        print(f"[*] {os.path.relpath(dst, rc.REPO)}: {len(text) // 1024} KB")


if __name__ == "__main__":
    main()
