#!/usr/bin/env python3
"""Monta as ferramentas que deixam o CELULAR gerar o código do jogo (docs/PLANO_APP_ANDROID.md).

O código do jogo é derivado do executável da Capcom e não vai no APK (D7). Para o jogador não
precisar de um PC, o APK leva o tradutor e um compilador que rodam no próprio Android:

  * clang + lld 18 para aarch64-linux-android (compilados aqui, com o NDK r27);
  * Python 3.14 oficial para Android (python.org) + um lançador (libre5py.so);
  * capstone 5.0.7 (libcapstone.so) e pefile (Python puro);
  * os scripts do pipeline e o tools/pcrecomp.

O Android (targetSdk >= 29) só executa programas que vieram dentro do APK, na pasta de
bibliotecas nativas. Por isso cada executável vira um "lib*.so" em jniLibs:
libre5clang.so, libre5lld.so, libre5py.so. O resto (stdlib do Python, headers do clang,
sysroot, SDK do runtime, scripts) vai num zip em assets/, extraído na primeira vez.

    python scripts/build_android_compiler.py host      # llvm-tblgen/clang-tblgen do Windows
    python scripts/build_android_compiler.py llvm      # clang + lld para Android
    python scripts/build_android_compiler.py capstone
    python scripts/build_android_compiler.py launcher  # libre5py.so
    python scripts/build_android_compiler.py stage --sdk build/sdk-out/android-arm64
    python scripts/build_android_compiler.py all --sdk ...

Fontes em work/toolchain-src/ (baixadas por quem monta: llvm-project-18.1.8.src.tar.xz,
python-3.14.9-aarch64-linux-android.tar.gz, capstone 5.0.7). Saída: work/android-compiler/
(jniLibs/arm64-v8a/*.so e builder_tools.zip). Nada disso vai para o git.
"""
import argparse
import glob
import json
import os
import shutil
import subprocess
import sys
import tarfile
import zipfile

import re5common as rc

SRC = os.path.join(rc.REPO, "work", "toolchain-src")
OUT = os.path.join(rc.REPO, "work", "android-compiler")
LLVM_SRC = os.path.join(SRC, "llvm-project-18.1.8.src")
API = 26          # mínimo para rodar o clang/lld/Python (o app pede 29)
SDK_API = 29      # a API para a qual o código do jogo é compilado (sdk.json: --target=...android29)
TOOLS_FORMAT = 1


def ndk_root():
    cands = [os.environ.get("ANDROID_NDK_HOME"), os.environ.get("ANDROID_NDK_ROOT"),
             r"C:\Program Files\Unity\Hub\Editor\6000.3.27f1\Editor\Data\PlaybackEngines\AndroidPlayer\NDK"]
    sdk = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk", "ndk")
    if os.path.isdir(sdk):
        cands += sorted((os.path.join(sdk, d) for d in os.listdir(sdk) if d.startswith("27.")), reverse=True)
    for c in cands:
        if c and os.path.isfile(os.path.join(c, "build", "cmake", "android.toolchain.cmake")):
            return c
    sys.exit("NDK r27 não encontrado (ANDROID_NDK_HOME).")


def prebuilt(ndk):
    return glob.glob(os.path.join(ndk, "toolchains", "llvm", "prebuilt", "*"))[0]


def run(cmd, cwd=None):
    print("$ " + " ".join(str(c) for c in cmd), flush=True)
    subprocess.run([str(c) for c in cmd], cwd=cwd, check=True)


def fwd(p):
    return p.replace("\\", "/")


def stage_host():
    """llvm-tblgen e clang-tblgen para a máquina que compila (o build cruzado os chama)."""
    b = os.path.join(SRC, "build-host")
    run(["cmake", "-G", "Ninja", "-S", os.path.join(LLVM_SRC, "llvm"), "-B", b,
         "-DCMAKE_BUILD_TYPE=Release", "-DLLVM_ENABLE_PROJECTS=clang", "-DLLVM_TARGETS_TO_BUILD=AArch64",
         "-DLLVM_INCLUDE_TESTS=OFF", "-DLLVM_INCLUDE_EXAMPLES=OFF", "-DLLVM_INCLUDE_BENCHMARKS=OFF",
         "-DLLVM_INCLUDE_DOCS=OFF", "-DCLANG_INCLUDE_DOCS=OFF", "-DCLANG_INCLUDE_TESTS=OFF",
         "-DLLVM_ENABLE_ZLIB=OFF", "-DLLVM_ENABLE_ZSTD=OFF", "-DLLVM_ENABLE_LIBXML2=OFF"])
    run(["cmake", "--build", b, "--target", "llvm-tblgen", "clang-tblgen"])


def stage_llvm(jobs):
    ndk = ndk_root()
    host_bin = os.path.join(SRC, "build-host", "bin")
    ext = ".exe" if os.name == "nt" else ""
    b = os.path.join(SRC, "build-android")
    # A fonte é extraída sem docs/ (só peso); o lld inclui lld/docs sempre, e o CMakeLists original
    # de lá só gera documentação com Sphinx.
    stub = os.path.join(LLVM_SRC, "lld", "docs", "CMakeLists.txt")
    if not os.path.isfile(stub):
        os.makedirs(os.path.dirname(stub), exist_ok=True)
        with open(stub, "w", encoding="utf-8") as f:
            f.write("# documentação do lld: não usada aqui (scripts/build_android_compiler.py)\n")
    run(["cmake", "-G", "Ninja", "-S", os.path.join(LLVM_SRC, "llvm"), "-B", b,
         f"-DCMAKE_TOOLCHAIN_FILE={fwd(ndk)}/build/cmake/android.toolchain.cmake",
         "-DANDROID_ABI=arm64-v8a", f"-DANDROID_PLATFORM=android-{API}", "-DANDROID_STL=c++_static",
         "-DCMAKE_BUILD_TYPE=Release", "-DLLVM_ENABLE_PROJECTS=clang;lld",
         "-DLLVM_TARGETS_TO_BUILD=AArch64", "-DLLVM_HOST_TRIPLE=aarch64-linux-android",
         "-DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-linux-android26",
         f"-DLLVM_TABLEGEN={fwd(host_bin)}/llvm-tblgen{ext}",
         f"-DCLANG_TABLEGEN={fwd(host_bin)}/clang-tblgen{ext}",
         f"-DLLVM_NATIVE_TOOL_DIR={fwd(host_bin)}",
         "-DLLVM_INCLUDE_TESTS=OFF", "-DLLVM_INCLUDE_EXAMPLES=OFF", "-DLLVM_INCLUDE_BENCHMARKS=OFF",
         "-DLLVM_INCLUDE_UTILS=OFF", "-DLLVM_INCLUDE_DOCS=OFF", "-DCLANG_INCLUDE_TESTS=OFF",
         "-DLLD_INCLUDE_DOCS=OFF",
         "-DCLANG_INCLUDE_DOCS=OFF", "-DLLVM_ENABLE_ZLIB=OFF", "-DLLVM_ENABLE_ZSTD=OFF",
         "-DLLVM_ENABLE_LIBXML2=OFF", "-DLLVM_ENABLE_TERMINFO=OFF", "-DLLVM_ENABLE_LIBEDIT=OFF",
         "-DLLVM_ENABLE_BINDINGS=OFF", "-DCLANG_ENABLE_ARCMT=OFF",
         "-DCLANG_ENABLE_STATIC_ANALYZER=OFF", "-DCLANG_PLUGIN_SUPPORT=OFF",
         "-DLLVM_ENABLE_PLUGINS=OFF", "-DLLVM_BUILD_TOOLS=OFF", "-DLLVM_ENABLE_THREADS=ON",
         # Com o NDK num caminho com espaço, o CMake chama o clang++ pelo nome curto (CLANG_~1.EXE) e o
         # driver, sem o "++" no nome, liga como C: falta a libc++. Força o modo C++ na ligação.
         "-DCMAKE_EXE_LINKER_FLAGS=--driver-mode=g++", "-DCMAKE_SHARED_LINKER_FLAGS=--driver-mode=g++"])
    run(["cmake", "--build", b, "--target", "clang", "lld", "--", f"-j{jobs}"])


def stage_capstone():
    ndk = ndk_root()
    src = os.path.join(SRC, "capstone-5.0.7")
    if not os.path.isdir(src):
        with tarfile.open(os.path.join(SRC, "capstone.tar.gz")) as t:
            t.extractall(SRC, filter="data")
    b = os.path.join(SRC, "build-capstone")
    run(["cmake", "-G", "Ninja", "-S", src, "-B", b,
         f"-DCMAKE_TOOLCHAIN_FILE={fwd(ndk)}/build/cmake/android.toolchain.cmake",
         "-DANDROID_ABI=arm64-v8a", f"-DANDROID_PLATFORM=android-{API}", "-DCMAKE_BUILD_TYPE=Release",
         "-DBUILD_SHARED_LIBS=ON", "-DCAPSTONE_BUILD_TESTS=OFF", "-DCAPSTONE_BUILD_CSTOOL=OFF",
         "-DCAPSTONE_ARCHITECTURE_DEFAULT=OFF", "-DCAPSTONE_X86_SUPPORT=ON"])
    run(["cmake", "--build", b])


def stage_launcher():
    """libre5py.so: executável PIE que chama Py_BytesMain. Mora em jniLibs para poder rodar."""
    ndk = ndk_root()
    py = os.path.join(SRC, "py", "prefix")
    if not os.path.isdir(py):
        os.makedirs(os.path.join(SRC, "py"), exist_ok=True)
        with tarfile.open(os.path.join(SRC, "python-android.tar.gz")) as t:
            t.extractall(os.path.join(SRC, "py"), filter="data")
    cc = os.path.join(prebuilt(ndk), "bin", "clang" + (".exe" if os.name == "nt" else ""))
    src = os.path.join(rc.REPO, "android", "builder", "re5py.c")
    os.makedirs(OUT, exist_ok=True)
    run([cc, f"--target=aarch64-linux-android{API}", "-O2", "-fPIE", "-pie",
         f"-I{py}/include/python3.14", src, f"-L{py}/lib", "-lpython3.14",
         "-Wl,-rpath,$ORIGIN", "-o", os.path.join(OUT, "libre5py.so")])


def _add_tree(zf, src, arc, skip=()):
    for root, dirs, files in os.walk(src):
        dirs[:] = [d for d in dirs if d not in skip]
        for fn in files:
            if fn.endswith((".pyc",)) or fn in skip:
                continue
            p = os.path.join(root, fn)
            zf.write(p, fwd(os.path.join(arc, os.path.relpath(p, src))))


def stage_stage(sdk_dir):
    """Junta tudo: jniLibs/arm64-v8a (executáveis e libs) e builder_tools.zip (o resto)."""
    ndk = ndk_root()
    pre = prebuilt(ndk)
    jni = os.path.join(OUT, "jniLibs", "arm64-v8a")
    os.makedirs(jni, exist_ok=True)
    # clang/lld: do build do LLVM, ou da cópia já sem símbolos em android-bin/ (o build tem 16 GB e
    # pode ser apagado depois do primeiro stage; android-bin/ basta para remontar o APK).
    keep = os.path.join(SRC, "android-bin")
    ba = os.path.join(SRC, "build-android", "bin")
    if not os.path.isfile(os.path.join(ba, "clang")) and os.path.isfile(os.path.join(keep, "clang")):
        ba = keep
    strip = os.path.join(pre, "bin", "llvm-strip" + (".exe" if os.name == "nt" else ""))
    copies = {
        os.path.join(ba, "clang"): "libre5clang.so",
        os.path.join(ba, "lld"): "libre5lld.so",
        os.path.join(OUT, "libre5py.so"): "libre5py.so",
        os.path.join(SRC, "py", "prefix", "lib", "libpython3.14.so"): "libpython3.14.so",
        os.path.join(SRC, "build-capstone", "libcapstone.so"): "libcapstone.so",
    }
    for s, d in copies.items():
        if not os.path.isfile(s):
            sys.exit(f"falta {s}: rode as etapas anteriores.")
        shutil.copy2(s, os.path.join(jni, d))
        run([strip, "--strip-unneeded", os.path.join(jni, d)])
    if ba != keep:      # guarda a cópia sem símbolos para remontar sem o build
        os.makedirs(os.path.join(keep, "lib", "clang", "18"), exist_ok=True)
        shutil.copy2(os.path.join(jni, "libre5clang.so"), os.path.join(keep, "clang"))
        shutil.copy2(os.path.join(jni, "libre5lld.so"), os.path.join(keep, "lld"))
        shutil.copytree(os.path.join(os.path.dirname(ba), "lib", "clang", "18", "include"),
                        os.path.join(keep, "lib", "clang", "18", "include"), dirs_exist_ok=True)

    sdk = os.path.abspath(sdk_dir)
    with open(os.path.join(sdk, "sdk.json"), encoding="utf-8") as f:
        meta = json.load(f)
    os.makedirs(os.path.join(OUT, "assets"), exist_ok=True)
    tools = os.path.join(OUT, "assets", "builder_tools.zip")
    py = os.path.join(SRC, "py", "prefix", "lib", "python3.14")
    with zipfile.ZipFile(tools + ".part", "w", zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("tools.json", json.dumps({"format": TOOLS_FORMAT, "python": "3.14",
                                              "clang": "18.1.8", "api": API}, indent=2))
        # stdlib sem testes, idle, tkinter, ensurepip (só peso)
        _add_tree(zf, py, "python/lib/python3.14",
                  skip=("test", "idlelib", "tkinter", "turtledemo", "ensurepip", "__pycache__", "site-packages",
                        # módulos que dependem do OpenSSL/SQLite (não vão no APK; o hashlib usa o próprio SHA-256)
                        "_ssl.cpython-314-aarch64-linux-android.so",
                        "_hashlib.cpython-314-aarch64-linux-android.so",
                        "_sqlite3.cpython-314-aarch64-linux-android.so"))
        import pefile
        zf.write(pefile.__file__, "python/site-packages/pefile.py")
        for m in ("ordlookup",):
            mp = os.path.join(os.path.dirname(pefile.__file__), m)
            if os.path.isdir(mp):
                _add_tree(zf, mp, f"python/site-packages/{m}", skip=("__pycache__",))
        cap = os.path.join(SRC, "capstone-5.0.7", "bindings", "python", "capstone")
        _add_tree(zf, cap, "python/site-packages/capstone", skip=("__pycache__", "lib", "include"))
        _add_tree(zf, os.path.join(os.path.dirname(ba), "lib", "clang", "18", "include")
                  if ba != keep else os.path.join(keep, "lib", "clang", "18", "include"),
                  "clang/lib/clang/18/include")
        # sysroot só do aarch64 e só da API do SDK (os flags pedem android29)
        other_api = tuple(str(n) for n in range(21, 40) if n != SDK_API)
        _add_tree(zf, os.path.join(pre, "sysroot"), "sysroot",
                  skip=("arm-linux-androideabi", "i686-linux-android", "x86_64-linux-android",
                        "riscv64-linux-android", "libc++_shared.so", "libc++experimental.a",
                        "tflite_support_libz.a") + other_api)
        # runtime do compilador: builtins e libunwind do aarch64 (o que o NDK liga por padrão)
        rtdir = glob.glob(os.path.join(pre, "lib", "clang", "*", "lib", "linux"))[0]
        zf.write(os.path.join(rtdir, "libclang_rt.builtins-aarch64-android.a"),
                 "clang/lib/clang/18/lib/linux/libclang_rt.builtins-aarch64-android.a")
        _add_tree(zf, os.path.join(rtdir, "aarch64"), "clang/lib/clang/18/lib/linux/aarch64")
        _add_tree(zf, sdk, "sdk", skip=("toolchain", "__pycache__", "sdk.json", "code_pages.json"))
        # hashes por página do código de referência (code_identity.py): o SDK antigo pode não ter
        exe = os.path.join(rc.REPO, "bin_input", "re5dx9.clean.exe")
        if not meta.get("code_pages") and os.path.isfile(exe):
            import code_identity
            zf.writestr("sdk/code_pages.json", json.dumps(code_identity.page_hashes(exe)))
            meta["code_pages"] = "code_pages.json"
        elif meta.get("code_pages"):
            zf.write(os.path.join(sdk, meta["code_pages"]), "sdk/" + meta["code_pages"])
        meta.pop("toolchain", None)
        zf.writestr("sdk/sdk.json", json.dumps(meta, indent=2))
        for s in ("pc_builder.py", "run_lift.py", "re5common.py", "recon.py", "code_identity.py",
                  "device_builder.py"):
            zf.write(os.path.join(rc.REPO, "scripts", s), f"scripts/{s}")
        _add_tree(zf, os.path.join(rc.REPO, "config"), "config")
        _add_tree(zf, os.path.join(rc.REPO, "tools", "pcrecomp", "tools"), "tools/pcrecomp/tools",
                  skip=("__pycache__",))
        _add_tree(zf, os.path.join(rc.REPO, "tools", "pcrecomp", "runtime"), "tools/pcrecomp/runtime",
                  skip=("__pycache__",))
    os.replace(tools + ".part", tools)
    print(f"[*] {jni}: " + ", ".join(f"{n} {os.path.getsize(os.path.join(jni, n)) / 1e6:.0f} MB"
                                     for n in sorted(os.listdir(jni))))
    print(f"[*] {tools}: {os.path.getsize(tools) / 1e6:.0f} MB; SDK alvo {meta.get('target')}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("step", choices=["host", "llvm", "capstone", "launcher", "stage", "all"])
    ap.add_argument("--sdk", default=os.path.join(rc.REPO, "build", "sdk-out", "android-arm64"))
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 8)
    a = ap.parse_args()
    steps = ["host", "llvm", "capstone", "launcher", "stage"] if a.step == "all" else [a.step]
    for s in steps:
        print(f"== {s} ==", flush=True)
        if s == "host":
            stage_host()
        elif s == "llvm":
            stage_llvm(a.jobs)
        elif s == "capstone":
            stage_capstone()
        elif s == "launcher":
            stage_launcher()
        else:
            stage_stage(a.sdk)


if __name__ == "__main__":
    main()
