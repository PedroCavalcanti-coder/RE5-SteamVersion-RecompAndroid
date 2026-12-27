"""scripts/nucleos_android.py: uso, fila e núcleo por thread a partir de uma gravação sintética."""
import importlib.util
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("nucleos_android", ROOT / "scripts" / "nucleos_android.py")
N = importlib.util.module_from_spec(spec)
spec.loader.exec_module(N)


def stat(tid, nome, ticks, nucleo):
    v = ["0"] * 50
    v[0], v[11], v[12], v[36] = "S", str(ticks), "0", str(nucleo)
    return "S %d (%s) %s" % (tid, nome, " ".join(v))


def grava(passos):
    out = ["P 0 0,1,2,3, 2000000", "P 4 4,5,6,7, 2400000"]
    for i, (ta, tb) in enumerate(passos):
        out += ["T %d.0 10:00:%02d" % (1000 + 2 * i, 2 * i), "C 0 1000000 2000000", "C 4 2000000 2400000", "G 80 221000 455000",
                stat(11, "re5 (main) x", ta, 5), stat(12, "g004278D0", tb, 1),
                "W 11/schedstat:%d %d 9" % (ta * 10**7, i * 10**9), "W 12/schedstat:1 0 9"]
    return "\n".join(out)


class NucleosAndroid(unittest.TestCase):
    def test_uso_fila_e_nucleo(self):
        g, s = N.parse(grava([(0, 0), (100, 20), (200, 40)]))
        assert N.big_cpus(g) == {4, 5, 6, 7}
        wall, th, clocks, gpu = N.summary(g, s)
        assert wall == 4 and [t["nome"] for t in th] == ["re5 (main) x", "g004278D0"]
        assert th[0]["uso"] == 50 and th[0]["fila"] == 50 and th[0]["grandes"] == 100
        assert th[1]["uso"] == 10 and th[1]["fila"] == 0 and th[1]["grandes"] == 0
        assert clocks == {0: 1000, 4: 2000} and gpu == (80, 221, 455)

    def test_thread_nova_e_pausa_nao_contam(self):
        g, s = N.parse(grava([(0, 0), (100, 0)]))
        s[1]["th"][99] = dict(nome="nova", cpu=500.0, nucleo=4)   # nasceu entre as duas: sem base, fora da conta
        s.append(dict(s[1], t=s[1]["t"] + 60))                      # jogo fechado por 60 s
        wall, th, _, _ = N.summary(g, s)
        assert wall == 2 and all(t["nome"] != "nova" for t in th)

    def test_so_um_grupo_nao_inventa_nucleo_grande(self):
        assert N.big_cpus({0: ([0, 1], 2000000)}) == set()


if __name__ == "__main__":
    unittest.main()
