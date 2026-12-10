"""scripts/make_sdk.py: o SDK não pode sair de um build atrasado em relação ao código (12/2026: o SDK do
RE5Builder levou o runtime de 26/11 e o fim de capítulo abortava no ISteamUserStats011::#15)."""
import os
import sys
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import make_sdk  # noqa: E402


class BuildAtual(unittest.TestCase):
    def test_ninja_sem_trabalho_e_atual(self):
        self.assertTrue(make_sdk.build_is_current("ninja: no work to do.\n"))

    def test_ninja_com_passos_esta_atrasado(self):
        out = "[1/3] Building C object runtime/CMakeFiles/re5_runtime.dir/src/win32/steam_api.c.o\n" \
              "[2/3] Linking CXX static library runtime/libre5_runtime.a\n"
        self.assertFalse(make_sdk.build_is_current(out))

    def test_saida_vazia_nao_conta_como_atual(self):
        self.assertFalse(make_sdk.build_is_current(""))


if __name__ == "__main__":
    unittest.main()
