"""Pastas do jogo e do save escolhidas pelo jogador: regras (Java puro, GameFoldersTest) e guardas nas telas."""
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_extract_progress import ROOT, SRC, find_jdk_tool  # noqa: E402


def read(n):
    with open(os.path.join(SRC, n), encoding="utf-8") as fh:
        return fh.read()


class Regras(unittest.TestCase):
    def test_java(self):
        javac, java = find_jdk_tool("javac"), find_jdk_tool("java")
        if not javac or not java:
            self.skipTest("sem JDK (javac/java)")
        with tempfile.TemporaryDirectory() as out:
            c = subprocess.run([javac, "-encoding", "UTF-8", "-d", out, os.path.join(SRC, "GameFolders.java"),
                                os.path.join(ROOT, "tests", "android", "GameFoldersTest.java")], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stdout + c.stderr)
            r = subprocess.run([java, "-cp", out, "com.re5.recompiled.GameFoldersTest"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


class Telas(unittest.TestCase):
    def test_pasta_do_jogador_nunca_e_apagada(self):
        s = read("LauncherActivity.java")
        corpo = s.split("private void confirmDeleteGame()")[1].split("\n    }\n")[0]
        self.assertLess(corpo.index("GameStorage.isCustom(this)"), corpo.index("GameStorage.deleteTree"))

    def test_sem_acesso_nao_troca_de_pasta_em_silencio(self):
        corpo = read("GameStorage.java").split("public static File gameDir(")[1].split("\n    }\n")[0]
        self.assertNotIn("exists", corpo.split("appDir(ctx)")[0])

    def test_id_vem_do_save_antes_do_sorteado(self):
        corpo = read("LanIdentity.java").split("static long stableId(")[1]
        self.assertLess(corpo.index("GameFolders.saveAccount"), corpo.index("prefs.getLong(PREF_ID"))

    def test_arquivo_do_seletor_nao_e_copiado_se_ha_caminho(self):
        self.assertIn("GameStorage.pathFromDocument(this, uri)", read("LauncherActivity.java"))

    def test_rar_nunca_e_copiado_antes_de_extrair(self):
        s = read("ArchiveExtractor.java")
        self.assertNotIn("copyToCache", s)
        self.assertNotIn("FileOutputStream(tempRar", s)

    def test_pede_a_pasta_do_save_depois_de_instalar(self):
        corpo = read("LauncherActivity.java").split("private void onExtractionDone(")[1].split("\n    }\n")[0]
        self.assertIn("offerSaveFolder()", corpo)

    def test_desinstalar_oferece_manter_os_dados(self):
        with open(os.path.join(ROOT, "android", "app", "src", "main", "AndroidManifest.xml"), encoding="utf-8") as fh:
            self.assertIn('android:hasFragileUserData="true"', fh.read())

    def test_jogar_exige_as_tres_etapas(self):
        corpo = read("LauncherActivity.java").split("private void refreshPlay(")[1].split("\n    }\n")[0]
        self.assertIn("(installed ? 0 : 1) + (codeReady ? 0 : 1) + (SaveSync.ready(this) ? 0 : 1)", corpo)
        self.assertIn("missing == 0 && !busy", corpo)
        self.assertIn("playButton.setEnabled(ready)", corpo)

    def test_pasta_apagada_volta_para_a_do_app_sem_perder_o_save(self):
        corpo = read("LauncherActivity.java").split("private void dropLostFolder()")[1].split("\n    }\n")[0]
        self.assertIn("!hasStoragePermission()", corpo)
        self.assertLess(corpo.index("GameFolders.carrySave"), corpo.index("setGameDir(this, null)"))

    def test_save_do_arquivo_nao_passa_por_cima_do_da_pasta(self):
        s = read("ExtractService.java")
        for fim in ("finish(null);", "finish(error);"):
            self.assertIn("keepSave(target);\n                " + fim, s.replace("\r\n", "\n"))
        self.assertIn("GameFolders.use(game, ext, true)", s)
        self.assertIn("!ExtractService.state.running) new Thread(() -> SaveSync.push", read("LauncherActivity.java"))

    def test_save_vai_para_a_pasta_ao_sair_do_jogo(self):
        self.assertIn("SaveSync.push", read("GameActivity.java").split("protected void onStop()")[1].split("\n    }\n")[0])


if __name__ == "__main__":
    unittest.main()
