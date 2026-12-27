"""0.3: a versão é a mesma em todo lugar, código de outra versão é recusado, e a versão única sai com a base do t8."""
import json
import os
import re
import sys
import unittest
import xml.etree.ElementTree as ET

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import device_builder as db  # noqa: E402
import pc_builder as pb  # noqa: E402

JAVA = "android/app/src/main/java/com/re5/recompiled/"
NS = "{http://schemas.android.com/apk/res/android}"


def read(p):
    with open(os.path.join(ROOT, p), encoding="utf-8") as f:
        return f.read()


class Versao(unittest.TestCase):
    def test_mesma_versao_em_todo_lugar(self):
        got = {
            "build.gradle": re.search(r"versionName '([^']+)'", read("android/app/build.gradle"))[1],
            "PackManager": re.search(r'String RELEASE = "([^"]+)"', read(JAVA + "PackManager.java"))[1],
            "steam_api": re.search(r'RE5_PORT_VERSION "([^"]+)"', read("runtime/src/win32/steam_api.c"))[1],
            "pc_builder": pb.PACK_RELEASE,
        }
        self.assertEqual(len(set(got.values())), 1, got)

    def test_retomada_nao_atravessa_versoes(self):
        k, old = db.work_key("a" * 64), pb.PACK_RELEASE
        try:
            pb.PACK_RELEASE = "0.0"
            self.assertNotEqual(db.work_key("a" * 64), k)
        finally:
            pb.PACK_RELEASE = old


class BaseDoT8(unittest.TestCase):
    """O que tirou fps no A54 (G-tudo) fica desligado em todo aparelho enquanto não houver medição nova."""

    def test_desligadas_por_padrao(self):
        for f, k in (("gfx/vk2/vk2_draw.c", "RE5VK2_EAGER_BARRIER"), ("gfx/vk2/vk2_draw.c", "RE5VK2_DS_DROP"),
                     ("gfx/vk2/vk2_res.c", "RE5VK2_CLEAR_PARK"), ("gfx/vk2/vk2_res.c", "RE5VK2_UPLOAD_RO"),
                     ("core/thread.c", "RE5_CPU_LOCAL")):
            self.assertRegex(read("runtime/src/" + f), r'getenv\("%s"\);\s*\w+ = e && \*e && \*e != \'0\';' % k)
        self.assertIn("!e || !*e || *e == '0' ? 0", read("runtime/src/gfx/vk2/vk2_mipgen.c"))
        self.assertIn("int m = e && *e ? atoi(e) : 0;", read("runtime/src/win32/kernel32_sync.c"))
        self.assertIn("g_fast = ff && *ff && *ff != '0' &&", read("runtime/src/core/thunks.c"))
        self.assertRegex(read("CMakeLists.txt"), r'option\(RE5_ANDROID_HOT_LAYOUT "[^"]*" OFF\)')


class Poda(unittest.TestCase):
    def run_prune(self, dead):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            cat, lst = os.path.join(d, "c.json"), os.path.join(d, "d.txt")
            with open(cat, "w") as f:
                json.dump({"functions": [dict(address=a, end=a + 32, size=32, entry_kind=k, is_thunk=False) for a, k in
                                         ((0x401000, "start"), (0x401010, "alias"), (0x401020, "alias"))]}, f)
            with open(lst, "w") as f:
                f.write(dead)
            n = pb.prune_dead(cat, lst)
            with open(cat) as f:
                return n, json.load(f)["functions"]

    def test_tira_e_ajusta(self):
        n, fs = self.run_prune("# x\n0x00401010\n0x00401000 0x00401007 start 0\n0x00401020 0x00401030 start 1\n")
        self.assertEqual((n, [(f["address"], f["size"], f["entry_kind"], f["is_thunk"]) for f in fs]),
                         (1, [(0x401000, 7, "start", False), (0x401020, 16, "start", True)]))

    def test_catalogo_diferente_e_recusado(self):
        with self.assertRaises(pb.BuilderError):
            self.run_prune("0x00409999\n")


class RecompLauncher(unittest.TestCase):
    def test_porta_de_saves(self):
        root = ET.fromstring(read("android/app/src/main/AndroidManifest.xml"))
        p = [x for x in root.iter("provider") if x.get(NS + "name") == "com.recomplauncher.savedoor.RecompSaveDoor"]
        self.assertEqual(len(p), 1)
        self.assertEqual(p[0].get(NS + "authorities"), "${applicationId}.recompsaves")
        place = p[0].find("meta-data").get(NS + "value")
        # a mesma pasta em que o app procura as conquistas e o save
        self.assertTrue(place.startswith("{external}/game/"))
        self.assertIn(place[len("{external}/game/"):] + "/conquistas.txt", read(JAVA + "Achievements.java"))
        self.assertIn("com.recomplauncher.app", [q.get(NS + "name") for q in root.iter("package")])

    def test_sessao_chega_ao_jogo(self):
        s = read(JAVA + "LauncherActivity.java")
        self.assertIn('"RL_SESSION", "RECOMPLAUNCHER"', s)
        self.assertIn("setIntent(intent);", s)

    def test_lista_de_conquistas_igual_ao_catalogo(self):
        lst = json.loads(read("docs/recomplauncher_conquistas.json"))["achievements"]
        api = re.findall(r'\{"(ACH_\w+)",', read(JAVA + "Achievements.java"))
        self.assertEqual([a["event"] for a in lst], api)
        self.assertEqual(len({a["id"] for a in lst}), 70)


if __name__ == "__main__":
    unittest.main()
