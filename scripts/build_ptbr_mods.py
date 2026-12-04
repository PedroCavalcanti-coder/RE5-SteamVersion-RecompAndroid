#!/usr/bin/env python3
"""Separa o pacote "Tradução e Dublagem do RE5 Gold" em duas pastas de mod (overlay do runtime).

O instalador do pacote sobrescreve arquivos do jogo (e guarda os originais em Backup/). Aqui o
jogo original não é tocado: comparamos a pasta já modificada com a pasta original e copiamos só o
que mudou (ou é novo) para:

    <saida>/ptbr-texto/nativePC_MT/...      textos, fontes, imagens e vídeos      
    <saida>/ptbr-dublagem/nativePC_MT/...   vozes (sound/...)                     

No celular, as duas pastas vão para <pasta do jogo>/mods/ . No launcher cada pasta aparece com uma chave
para ligar; as ligadas vão no RE5_MODS (ver runtime/src/core/vfs.c). Os outros idiomas do jogo continuam intactos.

Uso:
    python3 scripts/build_ptbr_mods.py
    python3 scripts/build_ptbr_mods.py --mod "bin_input/game com mods" --orig bin_input/game --out work/mods
"""
import argparse
import hashlib
import json
import os
import shutil
import sys

DATA = "nativePC_MT"


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for blk in iter(lambda: f.read(1 << 20), b""):
            h.update(blk)
    return h.digest()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mod", default="bin_input/game com mods", help="pasta do jogo com o pacote instalado")
    ap.add_argument("--orig", default="bin_input/game", help="pasta do jogo original")
    ap.add_argument("--out", default="work/mods", help="onde criar ptbr-texto/ e ptbr-dublagem/")
    ap.add_argument("--dry-run", action="store_true", help="só conta")
    a = ap.parse_args()

    mod_data = os.path.join(a.mod, DATA)
    orig_data = os.path.join(a.orig, DATA)
    for d in (mod_data, orig_data):
        if not os.path.isdir(d):
            sys.exit(f"não achei {d}")

    sets = {"ptbr-texto": [], "ptbr-dublagem": []}
    for dirpath, _, files in os.walk(mod_data):
        for name in files:
            src = os.path.join(dirpath, name)
            rel = os.path.relpath(src, mod_data)
            org = os.path.join(orig_data, rel)
            if os.path.isfile(org) and os.path.getsize(org) == os.path.getsize(src) and md5(org) == md5(src):
                continue  # igual ao original: não é parte do mod
            top = rel.replace("\\", "/").split("/")[0].lower()
            sets["ptbr-dublagem" if top == "sound" else "ptbr-texto"].append((src, rel))

    info = {
        "ptbr-texto": "Tradução para português do Brasil: textos, menus, fontes, imagens e vídeos.",
        "ptbr-dublagem": "Dublagem em português do Brasil: as vozes dos personagens.",
    }
    autores = {
        "ptbr-texto": "Central de Traduções — Administração: MJay e WannaNowProductions · Tradução e revisão: MJay · Edição gráfica: MJay e TyAgO-ExTrEmE · Testes: MJay, TyAgO-ExTrEmE e WannaNowProductions · Ferramentas: MJay, ElevenLabs e Rask · Instalador: Brtraducoes (RevolutionJTG) e TyAgO-ExTrEmE",
        "ptbr-dublagem": "Central de Traduções — Vozes originais dubladas por IA · Administração: MJay e WannaNowProductions · Ferramentas: MJay, ElevenLabs e Rask · Testes: MJay, TyAgO-ExTrEmE e WannaNowProductions · Instalador: Brtraducoes (RevolutionJTG) e TyAgO-ExTrEmE",
    }
    for nome, itens in sets.items():
        total = sum(os.path.getsize(s) for s, _ in itens)
        print(f"{nome}: {len(itens)} arquivos, {total / 1048576:.0f} MB")
        if a.dry_run:
            continue
        for src, rel in itens:
            dst = os.path.join(a.out, nome, DATA, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copy2(src, dst)
        # mod.json: o que o launcher mostra embaixo do nome da pasta (acrescente "autores" se souber)
        with open(os.path.join(a.out, nome, "mod.json"), "w", encoding="utf-8") as f:
            json.dump({"descricao": info[nome], "autores": autores[nome]}, f, ensure_ascii=False, indent=1)
    if not a.dry_run:
        print(f"pronto em {a.out}; copie as duas pastas para <pasta do jogo>/mods/ no aparelho")


if __name__ == "__main__":
    main()
