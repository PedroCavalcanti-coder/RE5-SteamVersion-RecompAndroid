"""scripts/pgo_android.py: lê o que o llvm-profdata mostra e recusa treino que não chegou ao jogo."""
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "scripts"))
import pgo_android as p  # noqa: E402

SHOW = """Counters:
  L_00401000:
    Hash: 0x0a
    Counters: 3
    Block counts: [10, 0, 7]
  kernel32_sync.c;k_SetEvent:
    Hash: 0x0b
    Counters: 1
    Block counts: [900]
  L_00402000:
    Hash: 0x0c
    Counters: 2
    Block counts: [0, 0]
Instrumentation level: IR
Total functions: 3
"""


class Pgo(unittest.TestCase):
    def test_resumo(self):
        total, ran, top, hot = p.summary(SHOW)
        self.assertEqual((total, ran, top), (3, 2, 900))
        self.assertEqual(hot[0], (900, "kernel32_sync.c;k_SetEvent"))

    def run_merge(self, ran):
        d = tempfile.mkdtemp()
        out = os.path.join(d, "re5.profdata")

        def fake(cmd, **_):
            if "merge" in cmd:
                with open(cmd[cmd.index("-o") + 1], "wb") as f:
                    f.write(b"perfil")
                return mock.Mock(returncode=0, stderr="", stdout="")
            text = "".join("  L_%d:\n    Block counts: [%d]\n" % (i, 1) for i in range(ran))
            return mock.Mock(returncode=0, stderr="", stdout=text)

        with mock.patch.object(p, "profdata_tool", return_value="llvm-profdata"), \
                mock.patch.object(p.subprocess, "run", side_effect=fake):
            try:
                p.merge(["a.profraw"], out, None)
            except SystemExit:
                return out, False
        return out, True

    def test_treino_curto_nao_vira_perfil(self):
        out, ok = self.run_merge(10)
        self.assertFalse(ok)
        self.assertEqual(os.listdir(os.path.dirname(out)), [])

    def test_treino_bom(self):
        out, ok = self.run_merge(p.MIN_FUNCS)
        self.assertTrue(ok)
        self.assertEqual(os.listdir(os.path.dirname(out)), ["re5.profdata"])


if __name__ == "__main__":
    unittest.main()
