"""scripts/pc_builder.py: validação da pasta do jogo e, principalmente, a limpeza segura.

A regra que estes testes seguram: apagar o lixo da tradução NUNCA pode apagar nem
alterar os arquivos do jogo do jogador.
"""
import importlib.util
import os
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "scripts"))
spec = importlib.util.spec_from_file_location("pc_builder", os.path.join(ROOT, "scripts", "pc_builder.py"))
pb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pb)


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


class ValidacaoDoJogo(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.game = os.path.join(self.tmp.name, "RE5")
        os.makedirs(self.game)

    def tearDown(self):
        self.tmp.cleanup()

    def test_sem_exe_limpo_explica(self):
        with self.assertRaises(pb.BuilderError) as e:
            pb.validate_game(self.game)
        self.assertIn("re5dx9.clean.exe", str(e.exception))

    def test_arquivo_que_nao_e_pe_e_recusado(self):
        touch(os.path.join(self.game, "re5dx9.clean.exe"), b"MZ qualquer coisa")
        os.makedirs(os.path.join(self.game, "nativePC_MT"))
        with self.assertRaises(pb.BuilderError) as e:
            pb.validate_game(self.game)
        self.assertIn("executável", str(e.exception))

    def test_sha_desconhecido_passa_com_aviso_se_nao_ha_protecao(self):
        # O portão é a proteção, não o SHA-256: um exe liftable diferente do de referência segue.
        import recon
        touch(os.path.join(self.game, "re5dx9.clean.exe"), b"MZ x")
        os.makedirs(os.path.join(self.game, "nativePC_MT"))
        orig = recon.analyze
        recon.analyze = lambda exe, known: {"liftable": True, "layers": []}
        try:
            info = pb.validate_game(self.game)
        finally:
            recon.analyze = orig
        self.assertFalse(info["known"])
        self.assertIn("SHA-256", info["warning"])

    def test_sha_desconhecido_com_protecao_e_recusado(self):
        import recon
        touch(os.path.join(self.game, "re5dx9.clean.exe"), b"MZ x")
        os.makedirs(os.path.join(self.game, "nativePC_MT"))
        orig = recon.analyze
        recon.analyze = lambda exe, known: {"liftable": False, "layers": ["SteamStub"]}
        try:
            with self.assertRaises(pb.BuilderError) as e:
                pb.validate_game(self.game)
        finally:
            recon.analyze = orig
        self.assertIn("SteamStub", str(e.exception))

    def test_sem_dados_do_jogo(self):
        touch(os.path.join(self.game, "re5dx9.clean.exe"))
        with self.assertRaises(pb.BuilderError) as e:
            pb.validate_game(self.game)
        self.assertIn("nativePC_MT", str(e.exception))

    def test_pasta_inexistente(self):
        with self.assertRaises(pb.BuilderError):
            pb.validate_game(os.path.join(self.tmp.name, "nao_existe"))


class Modos(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.t = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def test_mod_precisa_de_nativepc_mt(self):
        d = os.path.join(self.t, "ptbr-texto")
        os.makedirs(d)
        with self.assertRaises(pb.BuilderError):
            pb.validate_mod(d)
        os.makedirs(os.path.join(d, "nativePC_MT"))
        self.assertEqual(pb.validate_mod(d), "ptbr-texto")

    def test_nome_de_mod_com_ponto_e_virgula_e_recusado(self):
        # RE5_MODS usa ';' como separador (vfs.c): o nome não pode tê-lo.
        d = os.path.join(self.t, "a;b")
        os.makedirs(os.path.join(d, "nativePC_MT"))
        with self.assertRaises(pb.BuilderError):
            pb.validate_mod(d)

    def test_zip_nao_pode_ficar_no_jogo_nem_ser_pasta(self):
        game = os.path.join(self.t, "RE5")
        os.makedirs(game)
        with self.assertRaises(pb.BuilderError):
            pb.check_out_zip(os.path.join(game, "pacote.zip"), game)
        with self.assertRaises(pb.BuilderError):
            pb.check_out_zip(self.t, game)
        self.assertTrue(pb.check_out_zip(os.path.join(self.t, "pacote.zip"), game).endswith("pacote.zip"))


class Pacote(unittest.TestCase):
    """make_pack com arquivos de mentira: o zip tem o que o launcher do Android espera, e a
    pasta do jogador não muda."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = self.tmp.name
        self.game = os.path.join(t, "RE5")
        touch(os.path.join(self.game, "re5dx9.clean.exe"), b"MZexe")
        touch(os.path.join(self.game, "nativePC_MT", "x", "a.arc"), b"dados")
        self.mod = os.path.join(t, "ptbr-texto")
        touch(os.path.join(self.mod, "nativePC_MT", "x", "a.arc"), b"traduzido")
        touch(os.path.join(self.mod, "mod.json"), b"{}")
        self.so = os.path.join(t, "libre5.so")
        touch(self.so, b"ELF")
        self.info = {"exe": os.path.join(self.game, "re5dx9.clean.exe"), "sha256": "ab" * 32,
                     "known": False, "game_data": os.path.join(self.game, "nativePC_MT")}
        self.sdk = {"target": "android-arm64", "sdk_version": 2}
        self.zip = os.path.join(t, "pacote.zip")

    def tearDown(self):
        self.tmp.cleanup()

    def snapshot(self):
        return sorted((r, n, os.path.getsize(os.path.join(r, n)))
                      for r, _d, fs in os.walk(self.game) for n in fs)

    def test_conteudo_do_zip(self):
        antes = self.snapshot()
        m = pb.make_pack(self.zip, self.info, [self.mod], self.so, self.sdk, lambda s: None)
        import zipfile
        with zipfile.ZipFile(self.zip) as z:
            names = set(z.namelist())
            self.assertEqual(z.getinfo("nativePC_MT/x/a.arc").compress_type, zipfile.ZIP_STORED)
            man = __import__("json").loads(z.read("re5pack/manifest.json"))
        self.assertTrue({"re5dx9.clean.exe", "nativePC_MT/x/a.arc", "mods/ptbr-texto/nativePC_MT/x/a.arc",
                         "mods/ptbr-texto/mod.json", "re5pack/libre5.so", "re5pack/manifest.json"} <= names)
        self.assertEqual(man["exe_sha256"], "ab" * 32)
        self.assertEqual(man["mods"], ["ptbr-texto"])
        self.assertEqual(m["lib_size"], 4)
        self.assertEqual(self.snapshot(), antes)               # o jogo do jogador não mudou
        self.assertFalse(os.path.exists(self.zip + ".part"))

    def test_ordem_dos_mods_no_manifesto_topo_vence(self):
        outro = os.path.join(self.tmp.name, "ptbr-dublagem")
        touch(os.path.join(outro, "nativePC_MT", "x", "a.arc"), b"dublado")
        m = pb.make_pack(self.zip, self.info, [outro, self.mod], self.so, self.sdk, lambda s: None)
        self.assertEqual(m["mods"], ["ptbr-dublagem", "ptbr-texto"])      # a ordem dada é a prioridade
        self.assertEqual(m["mods_priority"], "first_wins")
        m2 = pb.make_pack(self.zip, self.info, [self.mod, outro], self.so, self.sdk, lambda s: None)
        self.assertEqual(m2["mods"], ["ptbr-texto", "ptbr-dublagem"])

    def test_mods_nao_sao_fundidos(self):
        # Cada mod entra separado: o jogador liga, desliga e reordena no celular.
        import zipfile
        pb.make_pack(self.zip, self.info, [self.mod], self.so, self.sdk, lambda s: None)
        with zipfile.ZipFile(self.zip) as z:
            self.assertEqual(z.read("nativePC_MT/x/a.arc"), b"dados")
            self.assertEqual(z.read("mods/ptbr-texto/nativePC_MT/x/a.arc"), b"traduzido")

    def test_cancelar_nao_deixa_zip_pela_metade(self):
        with self.assertRaises(pb.BuilderError):
            pb.make_pack(self.zip, self.info, [self.mod], self.so, self.sdk, lambda s: None,
                         cancel=lambda: True)
        self.assertFalse(os.path.exists(self.zip))
        self.assertFalse(os.path.exists(self.zip + ".part"))

    def test_mod_repetido_e_recusado(self):
        with self.assertRaises(pb.BuilderError):
            pb.make_pack(self.zip, self.info, [self.mod, self.mod], self.so, self.sdk, lambda s: None)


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
