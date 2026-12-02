"""Barra de progresso da extração no launcher Android: o cálculo (ExtractProgress.java, Java puro) e
o formato do texto do unrar que causou o bug (nome + \\b + NN% + OK na mesma linha).

O teste Java fica em tests/android/ExtractProgressTest.java; aqui ele é compilado e executado com o
javac do JDK (JAVA_HOME, o JBR do Android Studio ou o PATH). Sem JDK, esse teste é pulado.
"""
import glob
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SRC = os.path.join(ROOT, "android", "app", "src", "main", "java", "com", "re5", "recompiled")
TEST = os.path.join(ROOT, "tests", "android", "ExtractProgressTest.java")


def find_jdk_tool(name):
    exe = name + (".exe" if os.name == "nt" else "")
    cands = []
    if os.environ.get("JAVA_HOME"):
        cands.append(os.path.join(os.environ["JAVA_HOME"], "bin", exe))
    cands += glob.glob(os.path.join(os.environ.get("ProgramFiles", "C:/Program Files"),
                                    "Android", "Android Studio", "jbr", "bin", exe))
    found = shutil.which(name)
    if found:
        cands.append(found)
    for c in cands:
        if os.path.isfile(c):
            return c
    return None


class ExtractProgressJava(unittest.TestCase):
    def test_java_unit_tests(self):
        javac, java = find_jdk_tool("javac"), find_jdk_tool("java")
        if not javac or not java:
            self.skipTest("sem JDK (javac/java) para compilar o teste do launcher")
        with tempfile.TemporaryDirectory() as out:
            c = subprocess.run([javac, "-encoding", "UTF-8", "-d", out,
                                os.path.join(SRC, "ExtractProgress.java"), TEST],
                               capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stdout + c.stderr)
            r = subprocess.run([java, "-cp", out, "ExtractProgressTest"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("OK", r.stdout)


class ExtractorSource(unittest.TestCase):
    """Guardas contra a volta do bug: o progresso não pode depender do texto do unrar."""

    @classmethod
    def setUpClass(cls):
        def read(n):
            with open(os.path.join(SRC, n), encoding="utf-8") as fh:
                return fh.read()
        cls.rar, cls.svc, cls.ui = read("ArchiveExtractor.java"), read("ExtractService.java"), read("LauncherActivity.java")

    def test_rar_progress_comes_from_disk_not_from_unrar_text(self):
        self.assertIn("ExtractProgress.Frontier", self.rar)
        # o código antigo somava o tamanho pelo nome lido na linha do unrar (sujo de \b e %): não pode voltar
        self.assertNotIn("sizes.get(name", self.rar)

    def test_service_publishes_bytes_speed_and_eta(self):
        self.assertIn("onBytes", self.svc)
        self.assertIn("ExtractProgress.Rate", self.svc)
        self.assertIn("ExtractProgress.summary", self.svc)   # a notificação mostra %, GB, velocidade e restante

    def test_launcher_bar_is_visible_and_updated(self):
        self.assertIn("setProgressBackgroundTintList", self.ui)
        self.assertIn("setIndeterminateTintList", self.ui)
        self.assertIn("showExtraction", self.ui)
        self.assertIn("main.removeCallbacks(extractPoll)", self.ui)   # onPause: sem timer com a tela fora de vista

    def test_new_texts_are_translated(self):
        import json
        keys = ["restantes", "arquivos", "calculando velocidade…"]
        for lang in ("en", "es", "ja", "ru", "zh"):
            with open(os.path.join(ROOT, "android", "app", "src", "main", "assets", "i18n", lang + ".json"),
                      encoding="utf-8") as fh:
                d = json.load(fh)
            for k in keys:
                self.assertIn(k, d, f"{lang}.json sem a chave {k!r}")
        for k in keys:   # e o código realmente usa a chave
            self.assertTrue(re.search(r'L\.t\("' + re.escape(k) + r'"\)', self.ui), k)


class UnrarLineFormat(unittest.TestCase):
    """Reproduz o texto real do unrar (strings do binário assets/unrar) e mostra por que o parse antigo falhava."""

    LINE = "Extracting  " + "nativePC_MT/x/arquivo.arc".ljust(56) + "\b\b\b\b  0%\b\b\b\b 50%\b\b\b\b100%" + "\b\b\b\b\b     OK "

    def test_old_parse_never_matched_the_size_table(self):
        sizes = {"nativePC_MT/x/arquivo.arc": 123}
        display = self.LINE.strip().replace("Extracting ", "").strip()
        name = display[:-2].strip() if display.endswith("OK") else display   # o que o código antigo fazia
        self.assertNotIn(name.replace("\\", "/"), sizes)          # nome sujo: tamanho nunca achado => done = 0
        self.assertIn("\b", name)

    def test_one_line_per_file(self):
        # o texto inteiro do arquivo vem numa linha só: readLine() só a entrega quando o arquivo termina
        self.assertEqual(len(self.LINE.splitlines()), 1)


if __name__ == "__main__":
    unittest.main()
