#!/usr/bin/env python3
"""Inlining entre arquivos do código gerado (pós-processamento, não refaz o lift).

O lift põe as 72 mil funções em 168 arquivos; 67% das chamadas diretas cruzam arquivos e o GCC/clang
não inlinam entre arquivos (sem LTO). Cada chamada custa o prólogo da função, o salvamento/recarga dos
registradores em `c->` e as chamadas pequenas pagam isso sem fazer quase nada.

Este script lê generated/src (não o altera) e escreve generated/src_inl: cada arquivo recebe, antes da
primeira função, uma cópia `static inline always_inline` (I_<endereço>) das funções PEQUENAS que ele chama, e
as chamadas diretas a elas (RE5_CALL/RE5_TAILCALL) passam a usar a cópia. A função original continua existindo
(tabela de dispatch, chamadas indiretas). Uso:
    python scripts/inline_generated.py [--max-linhas 12] [--src generated/src] [--dst generated/src_inl]
Depois: cmake ... -DRE5_GENERATED_DIR=<repo>/generated/src_inl
"""
import argparse, glob, os, re, shutil, sys

FN = re.compile(r'^void (L_[0-9A-F]{8})\(CPU \*RE5_RESTRICT c\)\s*$')
CALL = re.compile(r'(RE5_(?:TAIL)?CALL)\(c, (L_[0-9A-F]{8})\)')

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--max-linhas', type=int, default=12, help='tamanho máximo do corpo da função inlinada')
    ap.add_argument('--src', default='generated/src')
    ap.add_argument('--dst', default='generated/src_inl')
    ap.add_argument('--sem-laco', action='store_true', help='não inlinar funções com laço (RE5_LOOP_BARRIER)')
    a = ap.parse_args()
    files = sorted(glob.glob(os.path.join(a.src, 're5_[0-9]*.c')))
    small = {}   # nome -> texto da cópia inline
    sizes = {}
    for p in files:
        lines = open(p, encoding='utf-8', errors='replace', newline='').read().split('\n')
        i = 0
        while i < len(lines):
            m = FN.match(lines[i].rstrip('\r'))
            if m and i + 1 < len(lines) and lines[i + 1].strip() == '{':
                j = i + 2
                while j < len(lines) and not lines[j].startswith('}'): j += 1
                body = lines[i + 2:j]
                if len(body) <= a.max_linhas and not (a.sem_laco and any('RE5_LOOP_BARRIER' in l for l in body)):
                    name = m.group(1)
                    txt = ['static inline __attribute__((always_inline)) void I_' + name[2:] + '(CPU *RE5_RESTRICT c)',
                           '{'] + [l.replace('RE5_COV(', 'RE5_COV(') for l in body] + ['}']
                    small[name] = '\n'.join(txt)
                i = j
            i += 1
    print('funcoes pequenas (<=%d linhas): %d' % (a.max_linhas, len(small)))
    os.makedirs(a.dst, exist_ok=True)
    for f in glob.glob(os.path.join(a.src, '*')):
        b = os.path.basename(f)
        if not re.match(r're5_[0-9]+\.c$', b): shutil.copy2(f, os.path.join(a.dst, b))
    rew = ins = 0
    for p in files:
        raw = open(p, encoding='utf-8', errors='replace', newline='').read()
        # funções do próprio arquivo: não reescreve a auto-chamada (recursão)
        used = set()
        cur = None
        out = []
        for line in raw.split('\n'):
            m = FN.match(line.rstrip('\r'))
            if m: cur = m.group(1)
            def sub(mm, cur=cur):
                if mm.group(2) in small and mm.group(2) != cur:
                    used.add(mm.group(2)); return '%s(c, I_%s)' % (mm.group(1), mm.group(2)[2:])
                return mm.group(0)
            out.append(CALL.sub(sub, line) if 'RE5_' in line and 'CALL(c, L_' in line else line)
        text = '\n'.join(out)
        if used:
            decl = sorted({m.group(2) for n in used for m in CALL.finditer(small[n])})
            block = ('/* cópias inline das funções pequenas chamadas daqui (scripts/inline_generated.py) */\n'
                     + ''.join('void %s(CPU *c);\n' % d for d in decl)
                     + '\n'.join(small[n] for n in sorted(used)) + '\n\n')
            tl = text.split('\n')
            fi = next(ix for ix, l in enumerate(tl) if FN.match(l.rstrip('\r')))
            if fi and tl[fi - 1].startswith('__attribute__'): fi -= 1
            text = '\n'.join(tl[:fi]) + '\n' + block + '\n'.join(tl[fi:])
            ins += len(used)
        rew += len(used)
        open(os.path.join(a.dst, os.path.basename(p)), 'w', encoding='utf-8', newline='').write(text)
    print('arquivos escritos em', a.dst, '| cópias inseridas:', ins)

main()
