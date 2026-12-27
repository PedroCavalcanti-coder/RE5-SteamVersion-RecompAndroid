"""Nenhuma correção de config/correcoes.json pode sumir do código-fonte; e o conferir_apk.py acusa o que faltar no APK."""
import json
import os
import re
import struct
import sys
import tempfile
import unittest
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import conferir_apk  # noqa: E402

APP = os.path.join(ROOT, "android", "app", "src", "main")


def read(*p):
    with open(os.path.join(ROOT, *p), encoding="utf-8") as f:
        return f.read()


FIXES = json.loads(read("config", "correcoes.json"))


def elf(symbols, text=b"codigo", extra=b"", hot=b"quente"):
    """ELF64 mínimo com .text, .rodata, .dynsym e .dynstr."""
    strtab, syms = b"\0", bytes(24)
    for s in symbols:
        syms += struct.pack("<IBBHQQ", len(strtab), 0x12, 0, 1, 0, 0)
        strtab += s.encode() + b"\0"
    parts = [(".text", 1, text), (".text_hot", 1, hot), (".rodata", 1, extra), (".dynsym", 11, syms), (".dynstr", 3, strtab)]
    names = b"\0" + b"".join(n.encode() + b"\0" for n, _, _ in parts) + b".shstrtab\0"
    parts.append((".shstrtab", 3, names))
    body, heads = b"", bytes(64)
    for n, t, d in parts:
        heads += struct.pack("<IIQQQQIIQQ", names.index(b"\0" + n.encode() + b"\0") + 1, t, 0, 0, 64 + len(body), len(d), 0, 0, 1, 0)
        body += d
    h = b"\x7fELF\x02\x01\x01" + bytes(9) + struct.pack("<HHIQQQIHHHHHH", 3, 183, 1, 0, 0, 64 + len(body), 0, 64, 0, 0, 64, len(parts) + 1, len(parts))
    return h + body + heads



class Codigo(unittest.TestCase):
    def test_o_codigo_quente_entra_na_comparacao(self):
        a = conferir_apk.text_hash(elf(["L_00401000"]))
        self.assertEqual(a, conferir_apk.text_hash(elf(["L_00C18010"], extra=b"outros dados")))
        self.assertNotEqual(a, conferir_apk.text_hash(elf(["L_00401000"], hot=b"outro")))
        self.assertNotEqual(a, conferir_apk.text_hash(elf(["L_00401000"], text=b"outro")))

class Fonte(unittest.TestCase):
    def test_cada_correcao_esta_no_codigo(self):
        for c in FIXES["correcoes"]:
            for path, needles in c.get("fonte", {}).items():
                src = read(path)
                for n in needles:
                    with self.subTest(c["id"], trecho=n):
                        self.assertTrue(n in src, "%s sumiu de %s (%s)" % (c["id"], path, c["relato"]))
            for path, (needle, least) in c.get("minimo", {}).items():
                with self.subTest(c["id"], trecho=needle):
                    self.assertGreaterEqual(read(path).count(needle), least, c["relato"])

    def test_sementes_do_catalogo(self):
        path = os.path.join(ROOT, "config", "catalog_seeds.txt")
        if not os.path.exists(path):
            self.skipTest("sem config/catalog_seeds.txt (fica fora do git)")
        seeds = read("config", "catalog_seeds.txt").upper()
        for c in FIXES["correcoes"]:
            for s in c.get("sementes", []):
                self.assertIn(s, seeds, c["relato"])

    def test_textos_do_convite_e_do_estilo_traduzidos(self):
        java = os.path.join(APP, "java", "com", "re5", "recompiled")
        with open(os.path.join(java, "PadStyle.java"), encoding="utf-8") as f:
            keys = re.findall(r'new Def\("\w+", "[^"]*", "([^"]+)"', f.read())
        self.assertEqual(len(keys), 13)
        keys += ["Aceitar", "Recusar", " quer entrar na sua sessao", "No controle: LB+A aceita, LB+B recusa",
                 "Estilo dos controles", "Controle do Xbox 360", "Formato da tela"]
        for lang in ("en", "es", "zh", "ru", "ja"):
            with open(os.path.join(APP, "assets", "i18n", lang + ".json"), encoding="utf-8") as f:
                d = json.load(f)
            self.assertEqual([k for k in keys if k not in d], [], lang)


class Apk(unittest.TestCase):
    FIX = {"correcoes": [{"id": "x", "so_simbolos": ["L_00C18010"], "so_textos": ["conquistas"], "dex": ["showJoinPrompt"]}]}

    def apk(self, so, dex=b"..showJoinPrompt..", extra=()):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        path = os.path.join(d.name, "a.apk")
        with zipfile.ZipFile(path, "w") as z:
            z.writestr("classes.dex", dex)
            if so is not None:
                z.writestr(conferir_apk.SO, so)
            for n in extra:
                z.writestr(n, b"MZ")
        self.so = os.path.join(d.name, "libre5.so")
        return path

    def test_apk_certo(self):
        so = elf(["L_00C18010"], extra=b"conquistas\0")
        p = self.apk(so)
        with open(self.so, "wb") as f:
            f.write(so)
        self.assertEqual(conferir_apk.check(p, self.FIX, self.so), [])

    def test_so_velho_e_acusado(self):   # o que aconteceu na 0.2.1
        p = self.apk(elf(["L_00401000"], text=b"velho"), dex=b"nada")
        with open(self.so, "wb") as f:
            f.write(elf(["L_00C18010"], text=b"novo", extra=b"conquistas"))
        self.assertEqual(len(conferir_apk.check(p, self.FIX, self.so)), 4)

    def test_publico_recusa_o_que_e_do_jogo(self):
        so = elf(["L_00C18010"], extra=b"conquistas\0")
        bad = conferir_apk.check(self.apk(so, extra=["assets/re5dx9.clean.exe"]), self.FIX, public=True)
        self.assertEqual(len(bad), 2)
        self.assertEqual(conferir_apk.check(self.apk(None), self.FIX, public=True), [])


if __name__ == "__main__":
    unittest.main()
