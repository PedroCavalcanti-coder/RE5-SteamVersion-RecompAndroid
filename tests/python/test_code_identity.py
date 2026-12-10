"""scripts/code_identity.py e o uso dele no pc_builder: dois despejos do mesmo jogo têm
arquivos diferentes e código igual; o que decide se as sementes do catálogo valem é o código."""
import importlib.util
import os
import struct
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import code_identity as ci  # noqa: E402

spec = importlib.util.spec_from_file_location("pc_builder", os.path.join(ROOT, "scripts", "pc_builder.py"))
pb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pb)

BASE = 0x400000


def make_pe(code, data=b"", header_pad=b""):
    """PE32 mínimo: .text (executável) e .data. `header_pad` muda o arquivo sem mudar o código."""
    def align(n, a):
        return (n + a - 1) // a * a
    fa, sa = 0x200, 0x1000
    nsec = 2
    hdr_size = align(0x40 + 4 + 20 + 224 + 40 * nsec + len(header_pad), fa)
    text_raw = align(len(code), fa)
    data_raw = align(max(len(data), 1), fa)
    text_rva, data_rva = sa, sa + align(len(code), sa)
    image = data_rva + align(max(len(data), 1), sa)
    dos = b"MZ" + b"\0" * 58 + struct.pack("<I", 0x40)
    coff = struct.pack("<HHIIIHH", 0x14C, nsec, 0, 0, 0, 224, 0x0102)
    opt = struct.pack("<HBBIIIIIIIIIHHHHHHIIIIHHIIIIII", 0x10B, 14, 0, text_raw, data_raw, 0,
                      text_rva, text_rva, data_rva, BASE, sa, fa, 6, 0, 0, 0, 6, 0, 0, image,
                      hdr_size, 0, 2, 0, 0x100000, 0x1000, 0x100000, 0x1000, 0, 16)
    opt += b"\0" * (16 * 8)
    def sec(name, vsize, rva, raw, ptr, ch):
        return struct.pack("<8sIIIIIIHHI", name, vsize, rva, raw, ptr, 0, 0, 0, 0, ch)
    secs = sec(b".text", len(code), text_rva, text_raw, hdr_size, 0x60000020)
    secs += sec(b".data", max(len(data), 1), data_rva, data_raw, hdr_size + text_raw, 0xC0000040)
    head = (dos + b"PE\0\0" + coff + opt + secs + header_pad).ljust(hdr_size, b"\0")
    return head + code.ljust(text_raw, b"\0") + data.ljust(data_raw, b"\0")


class Identidade(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.code = bytes((i * 7) & 0xFF for i in range(3 * 0x1000 + 100))

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, blob):
        p = os.path.join(self.tmp.name, name)
        with open(p, "wb") as f:
            f.write(blob)
        return p

    def test_despejos_diferentes_mesmo_codigo(self):
        a = self.write("a.exe", make_pe(self.code, b"estado 1"))
        b = self.write("b.exe", make_pe(self.code, b"outro estado da .data", b"IAT refeita"))
        with open(a, "rb") as fa, open(b, "rb") as fb:
            self.assertNotEqual(fa.read(), fb.read())
        self.assertEqual(ci.code_sha256(a), ci.code_sha256(b))
        r = ci.compare(b, ci.page_hashes(a))
        self.assertTrue(r["same"])
        self.assertEqual(r["fraction"], 1.0)
        self.assertEqual(r["bad"], [])

    def test_uma_pagina_diferente_e_localizada(self):
        a = self.write("a.exe", make_pe(self.code))
        mod = bytearray(self.code)
        mod[0x1000 + 5] ^= 0xFF
        b = self.write("b.exe", make_pe(bytes(mod)))
        r = ci.compare(b, ci.page_hashes(a))
        self.assertFalse(r["same"])
        self.assertEqual(r["matching"], 3)
        self.assertEqual(r["total"], 4)
        self.assertEqual(r["bad"], [BASE + 0x2000])     # .text começa em BASE+0x1000

    def test_filtra_sementes_das_paginas_diferentes(self):
        lines = ["# comentário", "00402010", "00403FFF", "00404000", ""]
        self.assertEqual(ci.filter_seeds(lines, [0x403000]), ["# comentário", "00402010", "00404000", ""])

    def test_paginas_nao_guardam_o_codigo(self):
        a = self.write("a.exe", make_pe(self.code))
        ref = ci.page_hashes(a)
        self.assertEqual(len(ref["pages"]), 4)
        self.assertTrue(all(len(h) == 16 for h in ref["pages"]))


class BuilderPeloCodigo(unittest.TestCase):
    """validate_exe: o arquivo pode ser outro; o código igual ao de referência vale."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.game = os.path.join(self.tmp.name, "RE5")
        os.makedirs(self.game)
        self.code = bytes((i * 13) & 0xFF for i in range(2 * 0x1000))
        self.ref = os.path.join(self.tmp.name, "ref.exe")
        with open(self.ref, "wb") as f:
            f.write(make_pe(self.code, b"ref"))
        import recon
        self._recon = recon.analyze
        recon.analyze = lambda exe, known: {"liftable": True, "layers": []}
        self._known = pb.rc.load_known_builds

    def tearDown(self):
        import recon
        recon.analyze = self._recon
        pb.rc.load_known_builds = self._known
        self.tmp.cleanup()

    def put_exe(self, code, data):
        with open(os.path.join(self.game, "re5dx9.clean.exe"), "wb") as f:
            f.write(make_pe(code, data))

    def test_code_sha_conhecido_vale_como_referencia(self):
        pb.rc.load_known_builds = lambda: [{"name": "ref", "sha256": "0" * 64, "liftable": True,
                                            "code_sha256": ci.code_sha256(self.ref)}]
        self.put_exe(self.code, b"meu despejo")
        info = pb.validate_exe(self.game)
        self.assertTrue(info["known"])
        self.assertEqual(info["build"], "ref")
        self.assertEqual(info["bad_pages"], [])

    def test_codigo_quase_igual_usa_sementes_filtradas(self):
        pb.rc.load_known_builds = lambda: []
        code = bytearray(self.code)
        code[10] ^= 1
        big = bytes(code) + self.code * 60          # 1 página diferente em 122
        ref_code = self.code + self.code * 60
        with open(self.ref, "wb") as f:
            f.write(make_pe(ref_code, b"ref"))
        self.put_exe(big, b"x")
        info = pb.validate_exe(self.game, ci.page_hashes(self.ref))
        self.assertTrue(info["known"])
        self.assertEqual(info["bad_pages"], [BASE + 0x1000])
        seeds = os.path.join(self.tmp.name, "seeds.txt")
        with open(seeds, "w") as f:
            f.write("00401010\n00402000\n")
        out = pb.seeds_for(seeds, info["bad_pages"], self.tmp.name)
        with open(out) as f:
            self.assertEqual(f.read().split(), ["00402000"])

    def test_codigo_diferente_fica_desconhecido(self):
        pb.rc.load_known_builds = lambda: []
        self.put_exe(bytes(len(self.code)), b"x")
        info = pb.validate_exe(self.game, ci.page_hashes(self.ref))
        self.assertFalse(info["known"])
        self.assertIn("0.0% igual", info["warning"])


if __name__ == "__main__":
    unittest.main()
