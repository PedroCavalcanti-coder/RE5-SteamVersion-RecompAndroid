"""scripts/rodada_android.py: o re5_env.txt do jogador volta igual, e a tabela por trecho sai certa."""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "scripts"))
import rodada_android as r  # noqa: E402


class Rodada(unittest.TestCase):
    def test_env_vai_e_volta(self):
        for old in ("RE5_GFX=vk2\n", "RE5_GFX=vk2\nRE5_FPS_LOG=0\n", "\n"):
            on = r.env_on(old)
            for k in r.KEYS:
                self.assertIn("\n" + k + "\n", on)
            self.assertEqual(r.env_on(on), on)   # ligar duas vezes não duplica
            self.assertEqual(r.env_off(on).rstrip("\n"), old.rstrip("\n"))

    def test_tabela(self):
        a = "12-23 15:00:%02d.000 I/RE5Native(1): [INFO ] d3d9      fps %s (Present 9) thunks 1 d3d9 2 draws 300 heap 4 dispatch 5 lock_ms 1.0 d3d9_ms 7.0 present_ms 2.5 query 8 query_false 3"
        b = "12-23 15:00:01.500 I/RE5Native(1): [INFO ] vk2       por s: quadros 30.0 envios 60.0 gpu_ms 800.0 (3 envios medidos) acquire_ms 0.1 fence_ms 4.0 em_voo_ms 5.0 submit_ms 1.0 queue_present_ms 0.0 thread_present_ms 0.0 mutex_ms 0.0 passes 900 uploads_cb_sep 0 uploads_cb_main 0"
        t = r.table([a % (0, "30.0"), b, a % (2, "20.0"), a % (6, "10.0")], 5)
        self.assertEqual(len(t), 2)
        self.assertEqual(t[0][0], "15:00:00")
        self.assertEqual((t[0][1]["fps"], t[0][1]["gpu_ms"], t[0][1]["passes"], t[0][1]["present"], t[0][1]["q_falsa"]), (25.0, 800.0, 900.0, 2.5, 3.0))
        self.assertEqual(t[1][1]["fps"], 10.0)


if __name__ == "__main__":
    unittest.main()
