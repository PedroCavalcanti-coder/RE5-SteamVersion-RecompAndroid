#!/usr/bin/env python3
"""Confere um APK pronto contra config/correcoes.json, antes de instalar ou publicar.

    python scripts/conferir_apk.py release/grupos/re5_x.apk --so build/android-g2/libre5.so [--publico]

A 0.2.1 saiu com um libre5.so velho: a correção estava no código e não no APK. Aqui se olha o que está DENTRO do APK:
símbolos e textos do libre5.so, textos do classes*.dex e, com --so, que o código é o mesmo da compilação.
--publico também recusa o que não pode ser distribuído (executável do jogo e código traduzido dele). Sai com 1 se algo faltar.
"""
import argparse
import hashlib
import json
import os
import struct
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SO = "lib/arm64-v8a/libre5.so"


def sections(b):
    """{nome: (offset, tamanho)} de um ELF64 little-endian."""
    if b[:6] != b"\x7fELF\x02\x01":
        raise ValueError("não é ELF64 little-endian")
    shoff = struct.unpack_from("<Q", b, 0x28)[0]
    entsz, n, stri = struct.unpack_from("<HHH", b, 0x3A)
    heads = [struct.unpack_from("<IIQQQQIIQQ", b, shoff + i * entsz) for i in range(n)]
    names = heads[stri][4]
    out = {}
    for h in heads:
        end = b.index(b"\0", names + h[0])
        out[b[names + h[0]:end].decode()] = (h[4], h[5] if h[1] != 8 else 0)   # 8 = NOBITS
    return out


def defined_symbols(b):
    """Símbolos definidos (não importados) do .dynsym."""
    s = sections(b)
    off, size = s[".dynsym"]
    stro, strs = s[".dynstr"]
    tab = b[stro:stro + strs]
    out = set()
    for i in range(off, off + size, 24):
        name, _info, _other, shndx = struct.unpack_from("<IBBH", b, i)
        if shndx and name:
            out.add(tab[name:tab.index(b"\0", name)].decode("utf-8", "replace"))
    return out


def text_hash(b):
    """De todo o código: além da .text, a .text_hot (config/android_hot.ld) ou as .text$hNNNNN, onde moram as
    funções mais quentes do jogo e o dispatch. Só com a .text, dois .so diferentes justo ali passavam por iguais."""
    h = hashlib.sha256()
    for name, (off, size) in sorted(sections(b).items()):
        if name.startswith(".text"):
            h.update(name.encode() + b"\0" + b[off:off + size])
    return h.hexdigest()


def check(apk, fixes, so_path=None, public=False):
    """Lista de problemas (vazia = tudo certo)."""
    bad = []
    with zipfile.ZipFile(apk) as z:
        names = z.namelist()
        dex = b"".join(z.read(n) for n in names if n.startswith("classes") and n.endswith(".dex"))
        so = z.read(SO) if SO in names else None
        exe = [n for n in names if n.lower().endswith("re5dx9.clean.exe")]
    if so is None:
        if not public:
            bad.append("sem " + SO)
        syms = set()
    else:
        syms = defined_symbols(so)
        if so_path:
            with open(so_path, "rb") as f:
                if text_hash(f.read()) != text_hash(so):
                    bad.append("o libre5.so do APK não é o de " + so_path)
    for c in fixes["correcoes"]:
        if so is not None:
            bad += ["%s: falta o símbolo %s no libre5.so" % (c["id"], s) for s in c.get("so_simbolos", []) if s not in syms]
            bad += ["%s: falta o texto '%s' no libre5.so" % (c["id"], t) for t in c.get("so_textos", []) if t.encode() not in so]
        bad += ["%s: falta '%s' no app (dex)" % (c["id"], t) for t in c.get("dex", []) if t.encode() not in dex]
    if public:
        bad += ["arquivo do jogo no APK: " + n for n in exe]
        if any(s.startswith("L_00") for s in syms):
            bad.append("código traduzido do jogo dentro do libre5.so")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("apk")
    ap.add_argument("--so", help="libre5.so recém-compilado: tem de ter o mesmo código do APK")
    ap.add_argument("--publico", action="store_true")
    a = ap.parse_args()
    with open(os.path.join(ROOT, "config", "correcoes.json"), encoding="utf-8") as f:
        fixes = json.load(f)
    bad = check(a.apk, fixes, a.so, a.publico)
    for b in bad:
        print("FALTA  " + b)
    print("%s: %d correções conferidas, %d problema(s)" % (os.path.basename(a.apk), len(fixes["correcoes"]), len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
