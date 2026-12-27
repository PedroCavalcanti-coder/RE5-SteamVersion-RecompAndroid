#!/usr/bin/env python3
"""Confere o código traduzido antes de publicar: nenhuma função pode desviar para um endereço que ficou de fora do catálogo
(o jogo fecharia ali) e, com --ref, ele tem de ser igual ao que foi testado nos aparelhos.

    python scripts/conferir_codigo.py <pasta src> [--ref <pasta do código testado>] [--dead config/catalog_dead.txt]
"""
import argparse
import glob
import os
import re
import sys

REF = re.compile(r"dispatch\w*\(c, 0x([0-9A-Fa-f]{8})u|RE5_(?:TAIL)?CALL\(c, L_([0-9A-F]{8})")


def tabela(d):
    with open(os.path.join(d, "re5_dispatch_table.c"), encoding="utf-8") as f:
        return set(re.findall(r"\bL_([0-9A-F]{8})\b", f.read()))


def arquivos(d):
    return {os.path.basename(p): p for p in glob.glob(os.path.join(d, "re5_0*.c"))}


def soltos(d, removidas):
    """Endereços removidos do catálogo para os quais o código ainda desvia."""
    tab, out = tabela(d), set()
    for p in arquivos(d).values():
        with open(p, encoding="utf-8") as f:
            out |= {(a or b).upper() for a, b in REF.findall(f.read())}
    return sorted((out & removidas) - tab)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src")
    ap.add_argument("--ref")
    ap.add_argument("--dead", default=os.path.join(os.path.dirname(__file__), "..", "config", "catalog_dead.txt"))
    a = ap.parse_args()
    with open(a.dead, encoding="utf-8") as f:
        dead = {t[0][2:].upper() for t in map(str.split, f) if len(t) == 1 and t[0].startswith("0x")}
    s = soltos(a.src, dead)
    ruim = len(s)
    print(f"{len(tabela(a.src))} funções; desvios para endereço removido: {len(s)} {s[:10]}")
    if a.ref:
        x, y = arquivos(a.src), arquivos(a.ref)
        dif = [n for n in sorted(set(x) | set(y))
               if n not in x or n not in y or open(x[n], "rb").read() != open(y[n], "rb").read()]
        ruim += len(dif)
        print(f"arquivos diferentes do testado: {len(dif)} de {len(y)} {dif[:10]}")
    return 1 if ruim else 0


if __name__ == "__main__":
    sys.exit(main())
