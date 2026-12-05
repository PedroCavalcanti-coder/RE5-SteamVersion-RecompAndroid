"""recomplauncher.json (padrão do RecompLauncher, docs/ADD-SUPPORT.md e DEVELOPERS.md do elripalda/RecompLauncher).

Teste offline: o schema oficial não é baixado aqui. A validação completa foi feita contra
https://recomplauncher.com/schema/recomplauncher.json (ver docs/STATUS.md); estes testes seguram as regras que importam para
o projeto não quebrar sem aviso: o programa existe, o argumento do jogo vai inteiro, nada sai de {install}/{data}.
"""
import json
import os
import re
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
PATH = os.path.join(ROOT, "recomplauncher.json")


def load():
    with open(PATH, encoding="utf-8") as f:
        return json.load(f)


def walk_strings(o):
    if isinstance(o, str):
        yield o
    elif isinstance(o, dict):
        for v in o.values():
            yield from walk_strings(v)
    elif isinstance(o, list):
        for v in o:
            yield from walk_strings(v)


class RecompLauncherJson(unittest.TestCase):
    def test_cabecalho(self):
        j = load()
        self.assertEqual(j["format"], 1)
        self.assertEqual(j["$schema"], "https://recomplauncher.com/schema/recomplauncher.json")
        # o repo é o deste projeto: um arquivo copiado de outro é tomado pelo outro projeto
        self.assertEqual(j["repo"], "PedroCavalcanti-coder/RE5-SteamVersion-RecompAndroid")

    def test_o_programa_e_o_que_o_pacote_traz(self):
        j = load()
        build_exe = open(os.path.join(ROOT, "scripts", "build_exe.py"), encoding="utf-8").read()
        for prog in j["start"]["program"]:
            self.assertIn(os.path.splitext(prog)[0], build_exe, "o PyInstaller não gera " + prog)

    def test_o_jogo_vai_num_argumento_so(self):
        # --game={input:game}, não "--game", "{input:game}" (padrão do launcher; um arquivo opcional some inteiro)
        args = load()["start"]["args"]
        self.assertIn("--game={input:game}", args)
        self.assertNotIn("{input:game}", args)

    def test_o_programa_entende_o_argumento(self):
        launcher = open(os.path.join(ROOT, "scripts", "pc_launcher.py"), encoding="utf-8").read()
        self.assertIn("game_arg", launcher)

    def test_so_escreve_em_install_e_data(self):
        for s in walk_strings(load().get("folders", {})):
            if s.startswith("{"):
                self.assertTrue(s.startswith(("{data}", "{install}")), s)
            self.assertNotIn("..", s)

    def test_nao_manda_nada_do_jogo(self):
        # nenhum caminho de arquivo do jogo, chave ou dado no arquivo
        texto = json.dumps(load())
        for proibido in ("nativePC_MT", ".arc", "prod.keys"):
            self.assertNotIn(proibido, texto)

    def test_o_pacote_leva_o_arquivo_no_topo(self):
        build_exe = open(os.path.join(ROOT, "scripts", "build_exe.py"), encoding="utf-8").read()
        self.assertIn('os.path.join(dist, "recomplauncher.json")', build_exe)

    def test_o_nome_do_zip_diz_sistema_e_processador(self):
        # o launcher escolhe o arquivo do PC pelas palavras do nome (windows, x64)
        build_exe = open(os.path.join(ROOT, "scripts", "build_exe.py"), encoding="utf-8").read()
        self.assertIn("windows-x64.zip", build_exe)

    def test_acoes_apontam_para_pastas_declaradas(self):
        j = load()
        for a in j.get("actions", []):
            if "open" in a:
                self.assertIn(a["open"], j["folders"])


if __name__ == "__main__":
    unittest.main()
