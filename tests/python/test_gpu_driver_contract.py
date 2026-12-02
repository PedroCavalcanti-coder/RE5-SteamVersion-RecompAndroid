"""Driver Vulkan customizado (Adreno): o contrato entre o app Java, o APK e o carregador nativo.

Sem aparelho Adreno não dá para carregar um driver de verdade; estas conferências pegam o que dá para
pegar sem ele: nomes de variáveis, ganchos empacotados, empacotamento do APK e traduções.
Ver docs/INTEGRACAO_DRIVERS_GPU.md.
"""
import json
import os
import re
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
JAVA = os.path.join(ROOT, "android", "app", "src", "main", "java", "com", "re5", "recompiled")
I18N = os.path.join(ROOT, "android", "app", "src", "main", "assets", "i18n")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as f:
        return f.read()


class GpuDriverContract(unittest.TestCase):
    def test_variaveis_de_ambiente_do_java_existem_no_nativo(self):
        java = read("android", "app", "src", "main", "java", "com", "re5", "recompiled", "GameActivity.java")
        native = read("runtime", "src", "gfx", "vk_loader.c")
        usadas = set(re.findall(r'nativeSetenv\("(RE5VK_[A-Z_]+)"', java))
        self.assertTrue({"RE5VK_HOOK_DIR", "RE5VK_DRIVER_PATH", "RE5VK_DRIVER_LIB", "RE5VK_DRIVER_TMP",
                         "RE5VK_DRIVER_STATUS"} <= usadas, usadas)
        for nome in usadas:
            self.assertIn('"%s"' % nome, native, "%s é definida no Java mas o vk_loader.c não a lê" % nome)

    def test_ganchos_do_adrenotools_empacotados(self):
        native = read("runtime", "src", "gfx", "vk_loader.c")
        ganchos = re.findall(r'"(lib[a-z_]+_hook(?:_impl)?\.so|libhook_impl\.so)"', native)
        self.assertGreaterEqual(len(set(ganchos)), 4, ganchos)
        for so in set(ganchos):
            self.assertTrue(os.path.isfile(os.path.join(ROOT, "android", "app", "src", "main", "jniLibs", "arm64-v8a", so)),
                            "%s falta em jniLibs/arm64-v8a: o APK não o levaria" % so)

    def test_apk_extrai_as_bibliotecas(self):
        # O adrenotools abre os ganchos pelo caminho do nativeLibraryDir: só existe com useLegacyPackaging.
        gradle = read("android", "app", "build.gradle")
        self.assertRegex(gradle, r"useLegacyPackaging\s+true")

    def test_status_do_nativo_e_lido_pelo_java(self):
        native = read("runtime", "src", "gfx", "vk_loader.c")
        java = read("android", "app", "src", "main", "java", "com", "re5", "recompiled", "GpuDriverManager.java")
        for chave in ("state", "reason", "driver", "device", "api"):
            self.assertIn('case "%s"' % chave, java)
            self.assertIn("%s=" % chave, native)
        # todo código de motivo gravado pelo nativo tem texto no app
        codigos = set(re.findall(r'"(env_invalid|hooks_missing|driver_missing|open_failed|no_gipa|not_mapped|'
                                 r'probe_failed|no_device|api_too_old|no_adrenotools)"', native))
        self.assertEqual(len(codigos), 10, codigos)
        for c in codigos:
            self.assertIn('case "%s"' % c, java, "o app não explica o motivo %s" % c)

    def test_driver_vale_em_adreno_e_mali_e_so_o_turbo_exige_adreno(self):
        # O gancho do AdrenoTools troca o HAL do Vulkan em qualquer GPU (o A54, Mali, aceita driver trocado):
        # nem a tela nem o GameActivity podem barrar por família. O Modo Turbo usa o kgsl: só Adreno.
        game = read("android", "app", "src", "main", "java", "com", "re5", "recompiled", "GameActivity.java")
        settings = read("android", "app", "src", "main", "java", "com", "re5", "recompiled", "SettingsActivity.java")
        self.assertIn("adreno && prefs.getBoolean(\"gfx_adreno_turbo\"", game)
        self.assertNotIn("a GPU não é Adreno", game)
        sec = settings[settings.index("private void buildDriverSection()"):]
        sec = sec[:sec.index("private void buildVulkanDriverRow()")]
        self.assertLess(sec.index("buildVulkanDriverRow();"), sec.index("GpuInfo.isAdreno()"))
        self.assertNotIn("disabledRow", sec)

    def test_traducoes_dos_textos_do_driver(self):
        # Todo L.t("...") de GpuDriverManager precisa de tradução em en/zh/ru/ja (o es pode igualar o português).
        java = read("android", "app", "src", "main", "java", "com", "re5", "recompiled", "GpuDriverManager.java")
        chaves = [json.loads('"%s"' % m) for m in re.findall(r'L\.t\(\s*"((?:[^"\\]|\\.)*)"\s*\)', java)]
        self.assertGreater(len(chaves), 20)
        for lang in ("en", "zh", "ru", "ja"):
            with open(os.path.join(I18N, lang + ".json"), encoding="utf-8") as f:
                tr = json.load(f)
            faltam = [k for k in chaves if k not in tr]
            self.assertEqual(faltam, [], "%s.json sem tradução de %s" % (lang, faltam))


if __name__ == "__main__":
    unittest.main()
