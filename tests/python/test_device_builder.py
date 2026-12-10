"""scripts/device_builder.py: o gerador de código que roda no celular.

O que estes testes seguram: o SDK do aparelho troca só o compilador e o ligador (o resto do
sdk.json é o do PC), e o re5pack/ que ele deixa na pasta do jogo é o mesmo formato que o
PackManager do app lê depois do zip do PC.
"""
import json
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
SCRIPTS = os.path.join(ROOT, "scripts")
sys.path.insert(0, SCRIPTS)
import device_builder as db  # noqa: E402
import pc_builder as pb  # noqa: E402


def fake_sdk(d):
    os.makedirs(d, exist_ok=True)
    meta = {"sdk_version": pb.SDK_VERSION, "target": "android-arm64", "cc": "clang",
            "cc_flags": ["--target=aarch64-none-linux-android29", "--sysroot={SYSROOT}", "-O1"],
            "include": ["include/0"], "link": ["-shared", "{SDK}/host/main.o", "{GAME_OBJECTS}"],
            "toolchain": {"cc": "toolchain/bin/clang.exe", "sysroot": "toolchain/sysroot",
                          "strip": "toolchain/bin/llvm-strip.exe"}}
    with open(os.path.join(d, "sdk.json"), "w", encoding="utf-8") as f:
        json.dump(meta, f)


class SdkDoAparelho(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.tools = self.tmp.name
        fake_sdk(os.path.join(self.tools, "sdk"))

    def tearDown(self):
        self.tmp.cleanup()

    def test_troca_compilador_ligador_e_sysroot(self):
        sdk = db.device_sdk(self.tools, "/bin-app")
        ext = ".exe" if os.name == "nt" else ""
        self.assertEqual(sdk["toolchain"]["cc"], os.path.join(os.path.abspath("/bin-app"), "clang" + ext))
        self.assertEqual(sdk["toolchain"]["sysroot"], os.path.join(self.tools, "sysroot"))
        self.assertEqual(sdk["toolchain"]["strip"], "")          # sem llvm-strip no aparelho
        self.assertTrue(sdk["cc_flags"][0].startswith("-resource-dir="))
        self.assertTrue(os.path.isabs(sdk["cc_flags"][0][len("-resource-dir="):]))
        self.assertIn("--target=aarch64-none-linux-android29", sdk["cc_flags"])
        self.assertTrue(any(t.startswith("--ld-path=") and t.endswith("ld.lld" + ext) for t in sdk["link"]))
        self.assertIn("{GAME_OBJECTS}", sdk["link"])

    def test_caminhos_relativos_viram_absolutos(self):
        # O compilador roda em outra pasta: sysroot e resource-dir relativos não seriam achados
        # (foi o que quebrou a primeira rodada completa no PC: 'stdlib.h' file not found).
        sdk = db.device_sdk(os.path.relpath(self.tools), "bin")
        self.assertTrue(os.path.isabs(sdk["toolchain"]["sysroot"]))
        self.assertTrue(os.path.isabs(sdk["toolchain"]["cc"]))
        self.assertTrue(os.path.isabs(sdk["cc_flags"][0][len("-resource-dir="):]))

    def test_caminho_absoluto_do_compilador_vence_o_dir_do_sdk(self):
        sdk = db.device_sdk(self.tools, os.path.join(self.tools, "bin"))
        os.makedirs(os.path.join(self.tools, "bin"))
        cc = sdk["toolchain"]["cc"]
        open(cc, "w").close()
        self.assertEqual(pb.sdk_compiler(sdk)[0], cc)


class PacoteNaPastaDoJogo(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = self.tmp.name
        self.game = os.path.join(t, "game")
        os.makedirs(self.game)
        self.exe = os.path.join(t, "work", "re5dx9.clean.exe")
        os.makedirs(os.path.dirname(self.exe))
        with open(self.exe, "wb") as f:
            f.write(b"MZ exe do jogador")
        self.so = os.path.join(t, "work", "libre5.so")
        with open(self.so, "wb") as f:
            f.write(b"\x7fELF codigo")
        self.sdk = {"target": "android-arm64", "sdk_version": pb.SDK_VERSION}

    def tearDown(self):
        self.tmp.cleanup()

    def test_manifesto_no_formato_do_packmanager(self):
        info = {"sha256": "ab" * 32, "known": True}
        m = db.write_pack(self.game, self.exe, info, self.so, self.sdk)
        with open(os.path.join(self.game, "re5pack", "manifest.json"), encoding="utf-8") as f:
            disk = json.load(f)
        self.assertEqual(disk, m)
        self.assertEqual(m["format"], pb.PACK_FORMAT)
        self.assertEqual(m["abi"], pb.PACK_ABI)
        self.assertEqual(m["target"], "android-arm64")
        self.assertEqual(m["exe"], "re5dx9.clean.exe")
        self.assertEqual(m["lib"], "re5pack/libre5.so")
        self.assertEqual(m["lib_size"], os.path.getsize(self.so))
        self.assertEqual(m["origin"], "celular")
        with open(os.path.join(self.game, "re5dx9.clean.exe"), "rb") as f:
            self.assertEqual(f.read(), b"MZ exe do jogador")
        self.assertFalse([n for n in os.listdir(os.path.join(self.game, "re5pack")) if n.endswith(".part")])

    def test_pasta_de_trabalho_por_executavel(self):
        self.assertNotEqual(db.work_key("a" * 64), db.work_key("b" * 64))
        self.assertEqual(db.work_key("a" * 64), db.work_key("a" * 64))


class SaidaParaOApp(unittest.TestCase):
    def test_erro_esperado_vira_linha_de_erro(self):
        with tempfile.TemporaryDirectory() as t:
            r = subprocess.run([sys.executable, os.path.join(SCRIPTS, "device_builder.py"), "--tools", t,
                                "--bin", t, "--exe", os.path.join(t, "nao.exe"), "--game", t, "--work", t],
                               capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(r.returncode, 2)
        last = [ln for ln in r.stdout.splitlines() if ln.startswith("@@")][-1]
        self.assertTrue(last.startswith("@@erro "), r.stdout)


if __name__ == "__main__":
    unittest.main()
