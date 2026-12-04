"""scripts/gpu_driver_check.py: as mesmas regras do app (DriverPackage.java) sobre pacotes .zip de driver."""
import io
import json
import os
import struct
import sys
import tempfile
import unittest
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import gpu_driver_check as chk  # noqa: E402


def elf(machine=183, cls=2, etype=3, hmi=True, needed=("libc.so",)):
    """ELF64 mínimo: cabeçalho, PT_LOAD, PT_DYNAMIC, .dynstr e .dynamic."""
    names = list(needed) + ["vulkan.adreno.so"]
    strs = b"\0"
    offs = {}
    for n in names:
        offs[n] = len(strs)
        strs += n.encode() + b"\0"
    if hmi:
        strs += b"HMI\0"
    strs += b"vkGetInstanceProcAddr\0"
    ph_off, str_off = 64, 64 + 2 * 56
    dyn_off = str_off + ((len(strs) + 15) & ~15)
    dyn = b"".join(struct.pack("<qQ", 1, offs[n]) for n in needed)
    dyn += struct.pack("<qQ", 14, offs["vulkan.adreno.so"]) + struct.pack("<qQ", 5, str_off)
    dyn += struct.pack("<qQ", 10, len(strs)) + struct.pack("<qQ", 0, 0)
    total = dyn_off + len(dyn)
    hdr = bytes([0x7F, 0x45, 0x4C, 0x46, cls, 1, 1]) + bytes(9)
    hdr += struct.pack("<HHIQQQIHHHHHH", etype, machine, 1, 0, ph_off, 0, 0, 64, 56, 2, 64, 0, 0)
    ph = struct.pack("<IIQQQQQQ", 1, 5, 0, 0, 0, total, total, 0x1000)
    ph += struct.pack("<IIQQQQQQ", 2, 6, dyn_off, dyn_off, dyn_off, len(dyn), len(dyn), 8)
    out = bytearray(total)
    out[0:len(hdr)] = hdr
    out[ph_off:ph_off + len(ph)] = ph
    out[str_off:str_off + len(strs)] = strs
    out[dyn_off:dyn_off + len(dyn)] = dyn
    return bytes(out)


META = {"schemaVersion": 1, "name": "Turnip Mesa 24.3", "vendor": "Mesa", "driverVersion": "24.3.0",
        "minApi": 27, "libraryName": "vulkan.ad07xx.so"}


class CheckZip(unittest.TestCase):
    def make(self, files):
        fd, path = tempfile.mkstemp(suffix=".zip")
        os.close(fd)
        self.addCleanup(os.unlink, path)
        with zipfile.ZipFile(path, "w") as z:
            for name, data in files.items():
                z.writestr(name, data)
        return path

    def pkg(self, prefix="", meta=None, lib=None, extra=None):
        files = {prefix + "meta.json": json.dumps(meta or META), prefix + "vulkan.ad07xx.so": lib or elf()}
        files.update(extra or {})
        return self.make(files)

    def test_pacote_valido_na_raiz_e_em_pasta(self):
        for prefix in ("", "turnip/"):
            meta, e, warns = chk.check_zip(self.pkg(prefix))
            self.assertEqual(meta["libraryName"], "vulkan.ad07xx.so")
            self.assertTrue(e["hmi"])
            self.assertEqual(e["soname"], "vulkan.adreno.so")
            self.assertEqual(e["needed"], ["libc.so"])
            self.assertEqual(warns, [])

    def test_recusas(self):
        casos = {
            "ICD sem HMI": self.pkg(lib=elf(hmi=False)),
            "x86-64": self.pkg(lib=elf(machine=62)),
            "arm 32 bits": self.pkg(lib=elf(machine=40, cls=1)),
            "executavel": self.pkg(lib=elf(etype=2)),
            "nao e ELF": self.pkg(lib=b"texto" * 50),
            "minApi alto": self.pkg(meta=dict(META, minApi=99)),
            "schema 2": self.pkg(meta=dict(META, schemaVersion=2)),
            "libraryName com pasta": self.pkg(meta=dict(META, libraryName="../x.so")),
            "libraryName sem .so": self.pkg(meta=dict(META, libraryName="vulkan")),
            "sem a lib": self.make({"meta.json": json.dumps(META)}),
            "sem meta": self.make({"vulkan.ad07xx.so": elf()}),
            "zip slip": self.pkg(extra={"../fora.so": b"x"}),
            "dois meta.json": self.pkg(extra={"b/meta.json": json.dumps(META)}),
            "meta quebrado": self.make({"meta.json": "{nao e json", "vulkan.ad07xx.so": elf()}),
        }
        for nome, path in casos.items():
            with self.subTest(nome):
                with self.assertRaises(chk.PackageError):
                    chk.check_zip(path)

    def test_dependencia_patcheada_ausente_avisa(self):
        path = self.pkg(lib=elf(needed=("libc.so", "notgsl.so")))
        _, _, warns = chk.check_zip(path)
        self.assertEqual(len(warns), 1)
        self.assertIn("notgsl.so", warns[0])
        path = self.pkg(lib=elf(needed=("libc.so", "notgsl.so")), extra={"notgsl.so": b"x"})
        self.assertEqual(chk.check_zip(path)[2], [])

    def test_so_do_gancho_do_apk_nao_e_driver(self):
        lib = os.path.join(ROOT, "android", "app", "src", "main", "jniLibs", "arm64-v8a", "libhook_impl.so")
        if not os.path.isfile(lib) or os.path.getsize(lib) < 1024:
            self.skipTest("libhook_impl.so (LFS) não baixado")
        with open(lib, "rb") as f:
            e = chk.read_elf(f.read())      # é um ELF aarch64 real: o leitor o entende...
        self.assertEqual(e["soname"], "libhook_impl.so")
        self.assertFalse(e["hmi"])         # ...mas não tem o HMI

    def test_cli(self):
        ok = self.pkg()
        self.assertEqual(chk.main([ok]), 0)
        self.assertEqual(chk.main([self.pkg(lib=elf(hmi=False))]), 1)
        self.assertEqual(chk.main([os.path.join(tempfile.gettempdir(), "nao_existe_xyz.zip")]), 1)


if __name__ == "__main__":
    unittest.main()
