"""As versões de teste têm de ligar exatamente uma coisa cada, com todas as chaves escritas e existentes no runtime."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import variantes_android as v  # noqa: E402


def chaves(nome):
    return dict(l.split("=") for l in v.texto(nome).splitlines() if not l.startswith("#"))


class Variantes(unittest.TestCase):
    def test_uma_diferenca_por_versao(self):
        base = chaves("A-base")
        self.assertEqual(set(base.values()), {"0"})
        for nome, (grupos, ordem, _) in v.VARIANTES.items():
            k = chaves(nome)
            self.assertEqual(set(k), set(base))
            ligadas = {c for c, x in k.items() if x != "0"}
            self.assertEqual(ligadas, {c for g in grupos for c in v.GRUPOS[g]}, nome)
            if nome not in ("A-base", "G-tudo", "H-gpu", "I-cpu"):
                self.assertEqual(len(grupos) + ordem, 1, nome)
        self.assertNotIn("0", chaves("G-tudo").values())

    def test_metades_somam_a_g(self):
        g, h, i = v.VARIANTES["G-tudo"], v.VARIANTES["H-gpu"], v.VARIANTES["I-cpu"]
        self.assertEqual(sorted(h[0] + i[0]), sorted(g[0]))
        self.assertEqual((h[1], i[1], g[1]), (False, True, True))

    def test_chaves_existem_no_runtime(self):
        fonte = "".join(p.read_text(encoding="utf-8", errors="replace") for p in (ROOT / "runtime/src").rglob("*.c"))
        for c in chaves("A-base"):
            self.assertIn(f'getenv("{c}")', fonte)


if __name__ == "__main__":
    unittest.main()
