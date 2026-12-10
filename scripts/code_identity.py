#!/usr/bin/env python3
"""Identidade do CÓDIGO do executável, não do arquivo.

Dois re5dx9.clean.exe feitos por pessoas diferentes a partir do mesmo re5dx9.exe da Steam
quase nunca têm o mesmo SHA-256: cabeçalho, tabela de imports refeita, .data despejada com
o jogo em outro estado, seções a mais. O que importa para o tradutor é o código (.text):
as sementes do catálogo (config/catalog_seeds.txt) são endereços de funções, e só valem
onde o código é o mesmo da versão de referência.

    python scripts/code_identity.py info  EXE           # hash do código e da seção
    python scripts/code_identity.py pages EXE --out P   # hashes por página (vai no SDK)
    python scripts/code_identity.py compare EXE P       # quanto do código bate com P

O arquivo de páginas guarda só hashes truncados de cada página de 4 KB do .text: não dá
para reconstruir o código a partir dele.
"""
import argparse
import hashlib
import json
import sys

import pefile

PAGE = 0x1000
PAGES_FORMAT = 1
MIN_MATCH = 0.99     # abaixo disso o código é de outra versão: sem sementes


def code_section(path):
    """(va_absoluto, bytes) da primeira seção executável, cortada no tamanho virtual."""
    pe = pefile.PE(path, fast_load=True)
    try:
        base = pe.OPTIONAL_HEADER.ImageBase
        for s in pe.sections:
            if s.Characteristics & 0x20000000:        # IMAGE_SCN_MEM_EXECUTE
                data = s.get_data()
                size = s.Misc_VirtualSize or len(data)
                data = data[:size].ljust(size, b"\0")
                return base + s.VirtualAddress, data
    finally:
        pe.close()
    raise ValueError("nenhuma seção executável")


def code_sha256(path):
    return hashlib.sha256(code_section(path)[1]).hexdigest()


def _page_hash(chunk):
    return hashlib.sha256(chunk).hexdigest()[:16]


def page_hashes(path):
    va, data = code_section(path)
    return {
        "format": PAGES_FORMAT,
        "page": PAGE,
        "va": va,
        "size": len(data),
        "code_sha256": hashlib.sha256(data).hexdigest(),
        "pages": [_page_hash(data[i:i + PAGE]) for i in range(0, len(data), PAGE)],
    }


def compare(path, ref):
    """Compara o código de `path` com as páginas de referência. Devolve
    {same, fraction, matching, total, bad (lista de VAs de páginas diferentes)}."""
    va, data = code_section(path)
    page = ref["page"]
    total = len(ref["pages"])
    if va != ref["va"]:
        return {"same": False, "fraction": 0.0, "matching": 0, "total": total,
                "bad": [], "reason": f"código começa em {va:#x}, a referência em {ref['va']:#x}"}
    bad, matching = [], 0
    for i, h in enumerate(ref["pages"]):
        chunk = data[i * page:(i + 1) * page]
        if chunk and _page_hash(chunk) == h:
            matching += 1
        else:
            bad.append(va + i * page)
    return {"same": hashlib.sha256(data).hexdigest() == ref["code_sha256"],
            "fraction": matching / total if total else 0.0, "matching": matching, "total": total,
            "bad": bad, "reason": None}


def filter_seeds(lines, bad_pages, page=PAGE):
    """Tira as sementes que caem em páginas cujo código difere da referência."""
    bad = set(bad_pages)
    out = []
    for ln in lines:
        s = ln.strip()
        if not s or s.startswith("#"):
            out.append(ln)
            continue
        try:
            addr = int(s.split()[0], 16)
        except ValueError:
            out.append(ln)
            continue
        if (addr & ~(page - 1)) not in bad:
            out.append(ln)
    return out


def load_pages(path):
    with open(path, encoding="utf-8") as f:
        ref = json.load(f)
    if ref.get("format") != PAGES_FORMAT:
        raise ValueError(f"formato de páginas {ref.get('format')}; esperado {PAGES_FORMAT}")
    return ref


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    i = sub.add_parser("info")
    i.add_argument("exe")
    p = sub.add_parser("pages")
    p.add_argument("exe")
    p.add_argument("--out", required=True)
    c = sub.add_parser("compare")
    c.add_argument("exe")
    c.add_argument("pages")
    a = ap.parse_args()
    if a.cmd == "info":
        va, data = code_section(a.exe)
        print(json.dumps({"va": hex(va), "size": len(data),
                          "code_sha256": hashlib.sha256(data).hexdigest()}, indent=2))
    elif a.cmd == "pages":
        with open(a.out, "w", encoding="utf-8") as f:
            json.dump(page_hashes(a.exe), f)
    else:
        r = compare(a.exe, load_pages(a.pages))
        print(f"código igual: {r['same']}; páginas iguais: {r['matching']}/{r['total']} "
              f"({r['fraction'] * 100:.2f}%)" + (f"; {r['reason']}" if r["reason"] else ""))
        return 0 if r["fraction"] >= MIN_MATCH else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
