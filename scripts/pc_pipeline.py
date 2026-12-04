#!/usr/bin/env python3
"""Ponto de entrada de console do pacote congelado (re5-pipeline.exe).

O RE5Builder.exe (janela) não tem console no Windows e perderia a saída dos programas filhos;
este executável, com console, roda o tradutor (--script run_lift.py ...) e o launcher o abre
sem janela visível, lendo a saída por pipe.
"""
import sys

import pc_builder

if __name__ == "__main__":
    sys.exit(pc_builder.main())
