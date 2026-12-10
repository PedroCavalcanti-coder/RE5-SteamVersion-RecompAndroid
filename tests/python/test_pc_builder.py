"""scripts/pc_builder.py: validação do executável, limpeza segura e o zip do código.

Regras que estes testes seguram: apagar o lixo da tradução NUNCA pode apagar nem alterar os
arquivos do jogador; o zip só leva o que o APK não pode ter; builder e app concordam no ABI.
"""
import importlib.util
import json
import os
import re
import sys
import tempfile
import unittest
import zipfile

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "scripts"))
spec = importlib.util.spec_from_file_location("pc_builder", os.path.join(ROOT, "scripts", "pc_builder.py"))
pb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pb)


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def touch(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


class LimpezaSegura(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.t = self.tmp.name
        self.game = os.path.join(self.t, "RE5")
        touch(os.path.join(self.game, "re5dx9.clean.exe"))
        touch(os.path.join(self.game, "nativePC_MT", "dados.arc"))

    def tearDown(self):
        self.tmp.cleanup()

    def test_apaga_so_a_pasta_de_trabalho(self):
        w = pb.make_work_dir(os.path.join(self.t, "work"), self.game)
        touch(os.path.join(w, "src", "re5_0001.c"))
        self.assertTrue(pb.remove_work_dir(w, self.game))
        self.assertFalse(os.path.exists(w))
        self.assertTrue(os.path.isfile(os.path.join(self.game, "re5dx9.clean.exe")))
        self.assertTrue(os.path.isfile(os.path.join(self.game, "nativePC_MT", "dados.arc")))

    def test_recusa_trabalho_dentro_do_jogo(self):
        with self.assertRaises(pb.BuilderError):
            pb.make_work_dir(os.path.join(self.game, "work"), self.game)
        self.assertEqual(sorted(os.listdir(self.game)), ["nativePC_MT", "re5dx9.clean.exe"])

    def test_recusa_trabalho_que_contem_o_jogo(self):
        with self.assertRaises(pb.BuilderError):
            pb.make_work_dir(self.t, self.game)

    def test_recusa_trabalho_igual_ao_jogo(self):
        with self.assertRaises(pb.BuilderError):
            pb.make_work_dir(self.game, self.game)

    def test_nao_apaga_pasta_sem_marcador(self):
        d = os.path.join(self.t, "documentos")
        touch(os.path.join(d, "importante.txt"))
        with self.assertRaises(pb.BuilderError):
            pb.remove_work_dir(d, self.game)
        with self.assertRaises(pb.BuilderError):
            pb.make_work_dir(d, self.game)
        self.assertTrue(os.path.isfile(os.path.join(d, "importante.txt")))

    def test_marcador_dentro_do_jogo_nao_vale(self):
        # Mesmo que alguém ponha o marcador na pasta do jogo, ela não é apagada.
        touch(os.path.join(self.game, pb.MARKER))
        with self.assertRaises(pb.BuilderError):
            pb.remove_work_dir(self.game, self.game)
        self.assertTrue(os.path.isfile(os.path.join(self.game, "re5dx9.clean.exe")))

    def test_pasta_inexistente_nao_e_erro(self):
        self.assertFalse(pb.remove_work_dir(os.path.join(self.t, "nada"), self.game))

    def test_reaproveita_trabalho_anterior(self):
        w = pb.make_work_dir(os.path.join(self.t, "work"), self.game)
        touch(os.path.join(w, "catalog.json"))
        self.assertEqual(pb.make_work_dir(w, self.game), w)


class ValidacaoDoExe(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = os.path.join(self.tmp.name, "RE5")
        os.makedirs(self.dir)

    def tearDown(self):
        self.tmp.cleanup()

    def test_pasta_sem_exe_limpo_explica(self):
        with self.assertRaises(pb.BuilderError) as e:
            pb.validate_exe(self.dir)
        self.assertIn("re5dx9.clean.exe", str(e.exception))

    def test_caminho_inexistente(self):
        with self.assertRaises(pb.BuilderError):
            pb.validate_exe(os.path.join(self.tmp.name, "nao_existe"))

    def test_arquivo_que_nao_e_pe_e_recusado(self):
        p = os.path.join(self.dir, "re5dx9.clean.exe")
        touch(p, b"MZ qualquer coisa")
        with self.assertRaises(pb.BuilderError) as e:
            pb.validate_exe(p)
        self.assertIn("executável", str(e.exception))

    def _com_recon(self, resultado):
        import recon
        p = os.path.join(self.dir, "qualquer_nome.exe")
        touch(p, b"MZ x")
        orig = recon.analyze
        recon.analyze = lambda exe, known: resultado
        try:
            return pb.validate_exe(p)
        finally:
            recon.analyze = orig

    def test_sha_desconhecido_passa_com_aviso_se_nao_ha_protecao(self):
        # O portão é a proteção, não o SHA-256: um exe liftable diferente do de referência segue.
        info = self._com_recon({"liftable": True, "layers": []})
        self.assertFalse(info["known"])
        self.assertIn("SHA-256", info["warning"])

    def test_sha_desconhecido_com_protecao_e_recusado(self):
        with self.assertRaises(pb.BuilderError) as e:
            self._com_recon({"liftable": False, "layers": ["SteamStub"]})
        self.assertIn("SteamStub", str(e.exception))

    def test_aceita_a_pasta_que_tem_o_exe(self):
        import recon
        touch(os.path.join(self.dir, "re5dx9.clean.exe"), b"MZ x")
        orig = recon.analyze
        recon.analyze = lambda exe, known: {"liftable": True, "layers": []}
        try:
            info = pb.validate_exe(self.dir)
        finally:
            recon.analyze = orig
        self.assertTrue(info["exe"].endswith("re5dx9.clean.exe"))

    def test_zip_nao_pode_ser_pasta_nem_o_proprio_exe(self):
        exe = os.path.join(self.dir, "re5dx9.clean.exe")
        touch(exe)
        with self.assertRaises(pb.BuilderError):
            pb.check_out_zip(self.dir, exe)
        with self.assertRaises(pb.BuilderError):
            pb.check_out_zip(exe, exe)
        with self.assertRaises(pb.BuilderError):
            pb.check_out_zip(os.path.join(self.tmp.name, "nao_existe", "x.zip"), exe)
        self.assertTrue(pb.check_out_zip(os.path.join(self.tmp.name, "codigo.zip"), exe).endswith("codigo.zip"))


class PacoteDoCodigo(unittest.TestCase):
    """make_code_pack com arquivos de mentira: o zip tem só o que o APK não pode ter, é pequeno
    e o executável do jogador não muda."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = self.tmp.name
        self.exe = os.path.join(t, "RE5", "re5dx9.clean.exe")
        touch(self.exe, b"MZexe" * 1000)
        self.so = os.path.join(t, "libre5.so")
        touch(self.so, b"\x7fELF" + b"\0" * 100000)
        self.info = {"exe": self.exe, "sha256": "ab" * 32, "known": False}
        self.sdk = {"target": "android-arm64", "sdk_version": 2}
        self.zip = os.path.join(t, "codigo.zip")

    def tearDown(self):
        self.tmp.cleanup()

    def test_conteudo_do_zip(self):
        antes = read_bytes(self.exe)
        m = pb.make_code_pack(self.zip, self.info, self.so, self.sdk, lambda s: None)
        with zipfile.ZipFile(self.zip) as z:
            names = set(z.namelist())
            man = json.loads(z.read("re5pack/manifest.json"))
            self.assertEqual(z.getinfo("re5pack/libre5.so").compress_type, zipfile.ZIP_DEFLATED)
        self.assertEqual(names, {"re5pack/manifest.json", "re5pack/libre5.so", "re5dx9.clean.exe"})
        self.assertEqual(man["exe_sha256"], "ab" * 32)
        self.assertEqual(man["abi"], pb.PACK_ABI)
        self.assertEqual(m["lib_size"], 100004)
        self.assertNotIn("mods", man)                           # mods não passam mais por aqui
        self.assertEqual(read_bytes(self.exe), antes)    # o exe do jogador não mudou
        self.assertFalse(os.path.exists(self.zip + ".part"))

    def test_sem_nativepc_mt_no_zip(self):
        # O jogo (nativePC_MT) não entra: o app o recebe pelo caminho de sempre.
        touch(os.path.join(os.path.dirname(self.exe), "nativePC_MT", "a.arc"), b"dados")
        pb.make_code_pack(self.zip, self.info, self.so, self.sdk, lambda s: None)
        with zipfile.ZipFile(self.zip) as z:
            self.assertFalse(any(n.startswith("nativePC_MT") for n in z.namelist()))

    def test_cancelar_nao_deixa_zip_pela_metade(self):
        with self.assertRaises(pb.BuilderError):
            pb.make_code_pack(self.zip, self.info, self.so, self.sdk, lambda s: None, cancel=lambda: True)
        self.assertFalse(os.path.exists(self.zip))
        self.assertFalse(os.path.exists(self.zip + ".part"))


class ContratoComOApp(unittest.TestCase):
    def test_abi_do_builder_igual_ao_do_app(self):
        java = os.path.join(ROOT, "android", "app", "src", "main", "java", "com", "re5", "recompiled", "PackManager.java")
        with open(java, encoding="utf-8") as f:
            m = re.search(r"public static final int ABI\s*=\s*(\d+);", f.read())
        self.assertIsNotNone(m, "PackManager.ABI não encontrado")
        self.assertEqual(int(m.group(1)), pb.PACK_ABI, "suba PACK_ABI (builder) e PackManager.ABI (app) juntos")

    def test_formato_do_manifesto_igual(self):
        java = os.path.join(ROOT, "android", "app", "src", "main", "java", "com", "re5", "recompiled", "PackManager.java")
        with open(java, encoding="utf-8") as f:
            m = re.search(r"public static final int FORMAT\s*=\s*(\d+);", f.read())
        self.assertEqual(int(m.group(1)), pb.PACK_FORMAT)


class Nucleos(unittest.TestCase):
    def test_regra_de_nucleos(self):
        # quad-core: todos menos 2; octa-core (e mais): todos menos 1
        self.assertEqual([pb.worker_count(n) for n in (1, 2, 3, 4)], [1, 1, 1, 2])
        self.assertEqual([pb.worker_count(n) for n in (6, 8, 12, 16)], [5, 7, 11, 15])

    def test_ram_limita_os_processos(self):
        gb = 2 ** 30
        self.assertEqual(pb.pick_jobs(1000, cores=16, ram=64 * gb), 15)      # sobra RAM: vale a regra dos núcleos
        self.assertEqual(pb.pick_jobs(1000, cores=16, ram=8 * gb), 6)        # 80% de 8 GB / 1000 MB
        self.assertEqual(pb.pick_jobs(1000, cores=16, ram=1 * gb), 1)        # nunca zero
        self.assertEqual(pb.pick_jobs(1000, cores=8, limit=3, ram=64 * gb), 3)

    def test_sem_saber_a_ram_vale_a_regra(self):
        orig = pb.available_ram
        pb.available_ram = lambda: None
        try:
            self.assertEqual(pb.pick_jobs(1000, cores=8), 7)
        finally:
            pb.available_ram = orig


class CacheDoCatalogo(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.sdk = {"_dir": self.tmp.name, "catalog_seeds": "s.txt"}
        touch(os.path.join(self.tmp.name, "s.txt"), b"004059DA\n")

    def tearDown(self):
        self.tmp.cleanup()

    def key(self, sha="a" * 64, known=True):
        return pb.catalog_cache_key({"sha256": sha, "known": known}, self.sdk)

    def test_mesma_entrada_mesma_chave(self):
        self.assertEqual(self.key(), self.key())

    def test_exe_diferente_ou_sementes_diferentes_mudam_a_chave(self):
        self.assertNotEqual(self.key(), self.key(sha="b" * 64))
        antes = self.key()
        touch(os.path.join(self.tmp.name, "s.txt"), b"004059DB\n")
        self.assertNotEqual(antes, self.key())

    def test_sementes_nao_entram_na_chave_de_exe_desconhecido(self):
        a = self.key(known=False)
        touch(os.path.join(self.tmp.name, "s.txt"), b"outra coisa\n")
        self.assertEqual(a, self.key(known=False))


class RecompLauncher(unittest.TestCase):
    """Sob o RecompLauncher (RECOMPLAUNCHER_DATA) o builder só grava em {data}; fora dele nada muda."""

    def setUp(self):
        self.old = os.environ.get("RECOMPLAUNCHER_DATA")
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        if self.old is None:
            os.environ.pop("RECOMPLAUNCHER_DATA", None)
        else:
            os.environ["RECOMPLAUNCHER_DATA"] = self.old
        self.tmp.cleanup()

    def test_tudo_em_data_sob_o_launcher(self):
        data = os.path.join(self.tmp.name, "recompdata")
        os.environ["RECOMPLAUNCHER_DATA"] = data
        self.assertEqual(pb.data_root(), os.path.abspath(data))
        for p in (pb.default_work_dir(), pb.default_cache_dir(), pb.default_output_zip()):
            self.assertTrue(pb._inside(p, data), p)
        self.assertTrue(pb.default_output_zip().endswith("RE5-jogo-decompilado.zip"))
        self.assertNotIn("..", pb.default_work_dir())

    def test_caches_em_data_cache(self):
        os.environ["RECOMPLAUNCHER_DATA"] = os.path.join(self.tmp.name, "recompdata")
        self.assertEqual(os.path.basename(pb.default_cache_dir()), "cache")      # os backups do launcher deixam cache fora

    def test_fora_do_launcher_nada_muda(self):
        os.environ.pop("RECOMPLAUNCHER_DATA", None)
        self.assertIsNone(pb.data_root())
        self.assertIsNone(pb.default_output_zip())
        self.assertTrue(pb.default_work_dir().endswith(os.path.join("re5-builder", "work")))
        self.assertEqual(os.path.basename(pb.default_cache_dir()), "cache")

    def test_data_vazio_e_ignorado(self):
        os.environ["RECOMPLAUNCHER_DATA"] = ""
        self.assertIsNone(pb.data_root())

    def test_limpar_trabalho_em_data_continua_protegendo_o_jogo(self):
        game = os.path.join(self.tmp.name, "RE5")
        touch(os.path.join(game, "re5dx9.clean.exe"))
        os.environ["RECOMPLAUNCHER_DATA"] = os.path.join(self.tmp.name, "recompdata")
        w = pb.make_work_dir(pb.default_work_dir(), game)
        touch(os.path.join(w, "src", "a.c"))
        self.assertTrue(pb.remove_work_dir(w, game))
        self.assertTrue(os.path.isfile(os.path.join(game, "re5dx9.clean.exe")))

    def test_game_arg(self):
        self.assertEqual(pb.game_arg(["--game", "C:/x/re5dx9.clean.exe"]), "C:/x/re5dx9.clean.exe")
        self.assertEqual(pb.game_arg(["--game=C:/x y/re5dx9.clean.exe"]), "C:/x y/re5dx9.clean.exe")
        self.assertIsNone(pb.game_arg([]))
        self.assertIsNone(pb.game_arg(["--game"]))
        self.assertIsNone(pb.game_arg(["--game="]))
        self.assertIsNone(pb.game_arg(["--script", "run_lift.py"]))


class Sdk(unittest.TestCase):
    def test_sem_sdk_json(self):
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(pb.BuilderError):
                pb.load_sdk(d)

    def test_versao_errada(self):
        with tempfile.TemporaryDirectory() as d:
            touch(os.path.join(d, "sdk.json"), b'{"sdk_version": 1}')
            with self.assertRaises(pb.BuilderError):
                pb.load_sdk(d)


if __name__ == "__main__":
    unittest.main()


class EtapaDoRecompLauncher(unittest.TestCase):
    """pc_builder prepare: linhas 'progress', 'Already built', 'wrong-input' e a cópia guardada (keeps_copy)."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = self.tmp.name
        self.sdk = {"sdk_version": 2, "commit": "abc"}
        self.orig = (pb.validate_exe, pb.load_sdk, pb.load_ref_pages, pb.build)
        pb.load_sdk = lambda _s: self.sdk
        pb.load_ref_pages = lambda _s: None
        self.builds = []

        def fake_build(exe, out, sdk, jobs=None, log=print, progress=None):
            self.builds.append(exe)
            progress("lift", 0.5)
            with open(out, "w") as f:
                f.write("zip")
        pb.build = fake_build
        pb.validate_exe = lambda p, _r=None: {"exe": p, "sha256": "AA" if p.endswith(".exe") else "x", "build": "b",
                                     "known": True, "warning": None}

    def tearDown(self):
        pb.validate_exe, pb.load_sdk, pb.load_ref_pages, pb.build = self.orig
        self.tmp.cleanup()

    def run_prepare(self, game):
        import contextlib
        import io
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc_ = pb.prepare(game, os.path.join(self.d, "out", "z.zip"), "sdk", os.path.join(self.d, "keep"))
        return rc_, buf.getvalue()

    def test_linha_de_progresso_fica_na_faixa_do_passo(self):
        self.assertEqual(pb.prepare_line("lift", 0.0), "progress 0.100 Decompilando o executável (x86 -> C)")
        self.assertEqual(pb.prepare_line("lift", 1.0)[:14], "progress 0.450")
        self.assertEqual(pb.prepare_line("compilar", 2.0)[:14], "progress 0.900")

    def test_sem_copia_pede_o_executavel(self):
        rc_, out = self.run_prepare(None)
        self.assertEqual(rc_, 2)
        self.assertTrue(out.startswith("wrong-input game "))

    def test_executavel_errado_volta_para_a_escolha(self):
        def bad(_p, _r=None):
            raise pb.BuilderError("não achei re5dx9.clean.exe")
        pb.validate_exe = bad
        rc_, out = self.run_prepare(os.path.join(self.d, "x"))
        self.assertEqual(rc_, 2)
        self.assertIn("wrong-input game não achei", out)

    def test_constroi_guarda_a_copia_e_depois_ja_esta_pronto(self):
        exe = os.path.join(self.d, "re5dx9.clean.exe")
        with open(exe, "wb") as f:
            f.write(b"MZ")
        rc_, out = self.run_prepare(exe)
        self.assertEqual(rc_, 0)
        self.assertIn("progress 0.275 Decompilando", out)
        self.assertTrue(os.path.isfile(os.path.join(self.d, "keep", "re5dx9.clean.exe")))
        self.assertTrue(os.path.isfile(os.path.join(self.d, "out", "z.zip.build.json")))
        # nova versão do launcher roda de novo, sem a cópia: mesmo SDK e exe guardado -> nada a fazer
        rc_, out = self.run_prepare(None)
        self.assertEqual((rc_, out.strip()), (0, "progress 1 Already built"))
        self.assertEqual(len(self.builds), 1)
        # SDK novo (release nova): refaz a partir da cópia guardada
        self.sdk = {"sdk_version": 2, "commit": "def"}
        rc_, out = self.run_prepare(None)
        self.assertEqual(rc_, 0)
        self.assertEqual(self.builds[-1], os.path.join(self.d, "keep", "re5dx9.clean.exe"))
