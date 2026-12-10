"""scripts/android_rotation_probe.py: leitura do logcat, do amostrador, do SurfaceFlinger e a tabela
antes/pico/queda/depois da rotação (a parte que não precisa de adb)."""
import os
import sys
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import android_rotation_probe as rp  # noqa: E402

PERIOD = 16_666_667   # 60 Hz


class LogLines(unittest.TestCase):
    def test_fps_line(self):
        ev = rp.parse_log_line("1765100000.250  4321  4400 I RE5Native: [INFO ] d3d9      fps 30.1 (Present 902) "
                               "thunks 1 d3d9 2 draws 3 heap 4 dispatch 5 lock_ms 1.0")
        self.assertEqual(ev, (1765100000.25, "fps", {"fps": 30.1}))

    def test_vk2_lines(self):
        t, kind, d = rp.parse_log_line(
            "1765100001.000  1  2 I RE5Native: [INFO ] vk2       por s: quadros 30.0 envios 61.0 gpu_ms 812.5 "
            "(30 envios medidos) acquire_ms 0.4 fence_ms 2.0 em_voo_ms 120.0 submit_ms 3.1 queue_present_ms 5.0 "
            "thread_present_ms 640.0 mutex_ms 0.2 passes 900 uploads_cb_sep 1 uploads_cb_main 0")
        self.assertEqual(kind, "vk2")
        self.assertEqual(d["quadros"], 30.0)
        self.assertEqual(d["gpu_ms"], 812.5)
        self.assertEqual(d["thread_present_ms"], 640.0)
        t, kind, d = rp.parse_log_line(
            "1765100001.010  1  2 I RE5Native: [INFO ] vk2       apresentação por s: tela_ms 16.67 quadros_na_tela 30 "
            "intervalo_ms 33.3 vsyncs 1:0 2:29 3:1 4+:0 margem_ms 2.5 espera_compositor_ms 9.1 | subopt_acquire 30 "
            "subopt_present 30 | jogo_ms 410.2 present_ms 580.0")
        self.assertEqual(kind, "vk2p")
        self.assertEqual(d["tela_ms"], 16.67)
        self.assertEqual((d["vsync1"], d["vsync2"], d["vsync3"], d["vsync4"]), (0, 29, 1, 0))
        self.assertEqual(d["subopt_present"], 30)
        self.assertEqual(d["present_ms"], 580.0)

    def test_vk2_without_display_timing(self):
        _, kind, d = rp.parse_log_line("1765100001.0 1 2 I RE5Native: [INFO ] vk2 apresentação por s: sem "
                                       "VK_GOOGLE_display_timing | subopt_acquire 0 subopt_present 31 | jogo_ms 1.0 "
                                       "present_ms 2.0")
        self.assertEqual(kind, "vk2p")
        self.assertNotIn("tela_ms", d)
        self.assertEqual(d["subopt_present"], 31)

    def test_rotation_and_dxvk(self):
        ev = rp.parse_log_line("1765100002.5 1 2 I RE5Native: [INFO ] user32    orientação da tela: 2 (1 paisagem, ...)")
        self.assertEqual(ev, (1765100002.5, "rot", {"orientacao": 2}))
        _, kind, d = rp.parse_log_line("1765100003.0 1 2 I RE5Native: info:  re5 present (ms por s, chamadas por s): "
                                       "queue_present 410 (30) acquire_antecipado 2 (30) acquire_jogo 0 (0) "
                                       "queue_submit 9 (90) espera_present 380 (30) espera_latencia 0 (30)")
        self.assertEqual(kind, "dxvk")
        self.assertEqual(d["queue_present"], 410)
        self.assertEqual(d["espera_present"], 380)

    def test_noise(self):
        self.assertIsNone(rp.parse_log_line("--------- beginning of main"))
        self.assertIsNone(rp.parse_log_line("1765100003.0 1 2 I RE5Native: [INFO ] vk2 primeiro Present"))


class Sampler(unittest.TestCase):
    def test_sample(self):
        s = rp.parse_sample("S 1765100000.5 754000 81 1844000 2400000 -1 16666666 41500\n")
        self.assertEqual(s["gpu_mhz"], 754.0)
        self.assertEqual(s["gpu_busy"], 81)
        self.assertEqual(s["cpu4_mhz"], 2400.0)
        self.assertEqual(s["cpu7_mhz"], -1.0)
        self.assertAlmostEqual(s["tela_ms"], 16.666666)
        self.assertEqual(s["temp_c"], 41.5)
        self.assertIsNone(rp.parse_sample("S 1 2"))
        s = rp.parse_sample("S 5 221000 80 1 1 1 16666667 -1 90 455000 2")
        self.assertEqual((s["rotacao_tela"], s["gpu_teto_mhz"], s["termico"]), (90, 455.0, 2))

    def test_devfreq(self):
        d = rp.parse_devfreq("D 1765100000.5 17000010.devfreq_mif=2093000 17000020.devfreq_int=-1 "
                             "gpu.mali=897000000 x=abc\n")
        self.assertEqual(d["t"], 1765100000.5)
        self.assertEqual(d["df_mif"], 2093.0)       # kHz
        self.assertNotIn("df_int", d)               # ilegível
        self.assertEqual(d["df_mali"], 897.0)       # Hz
        self.assertIsNone(rp.parse_devfreq("S 1 2 3"))


class SurfaceFlinger(unittest.TestCase):
    def test_latency_and_bins(self):
        # 3 quadros a cada 2 vsyncs, depois 3 a cada 3 vsyncs (o intervalo é que conta, não o fps)
        base = 50 * 10**9
        times = [base + i * 2 * PERIOD for i in range(4)] + [base + 6 * PERIOD + i * 3 * PERIOD for i in range(1, 4)]
        text = f"{PERIOD}\n" + "".join(f"{t - 5} {t} {t - 3_000_000}\n" for t in times)
        text += f"0 0 0\n{times[-1] + 1} {2**63 - 1} 0\n"   # vazio e pendente: fora
        period, frames = rp.parse_latency(text)
        self.assertEqual(period, PERIOD)
        self.assertEqual(len(frames), 7)
        known = rp.merge_frames({}, frames)
        rp.merge_frames(known, frames[2:])   # a leitura seguinte repete quadros
        self.assertEqual(len(known), 7)
        bins = rp.frame_bins(list(known.values()), 1000.0, PERIOD)
        b = bins[1050]
        self.assertEqual(b["fps_tela"], 6)
        self.assertEqual((b["v1"], b["v2"], b["v3"], b["v4"]), (0, 3, 3, 0))
        self.assertAlmostEqual(b["intervalo_ms"], (3 * 33.333 + 3 * 50.0) / 6, places=1)

    def test_clock_offset(self):
        frames = [(0, 10 * 10**9, 0), (0, 11 * 10**9, 0)]
        self.assertAlmostEqual(rp.clock_offset([(1000.05, frames), (1000.5, frames)]), 989.05)
        self.assertIsNone(rp.clock_offset([(1.0, [])]))

    def test_composition_rows(self):
        dump = ("HWC layers:\n Layer name\n  Z | Window Type | Comp Type | Transform | Disp Frame (LTRB)\n"
                " SurfaceView[com.re5.recompiled/com.re5.recompiled.GameActivity](BLAST)#812\n"
                "  rel 0 |  0 |     CLIENT |  ROT_90 | 0 0 2340 1080\n"
                " StatusBar#3\n  rel 0 | 2000 | DEVICE | 0 | 0 0 1 1\n")
        self.assertEqual(rp.composition_rows(dump), [("CLIENT", "ROT_90")])


class Android16(unittest.TestCase):
    def test_pick_layer(self):
        listing = ("RequestedLayerState{ecd9764 SurfaceView[com.re5.recompiled/com.re5.recompiled.GameActivity]@0#65596 parentId=1}\n"
                   "RequestedLayerState{Background for ecd9764 SurfaceView[com.re5.recompiled/x]@0#65598 parentId=2}\n"
                   "RequestedLayerState{ecd9764 SurfaceView[com.re5.recompiled/com.re5.recompiled.GameActivity]@0(BLAST)#65597 parentId=3}\n")
        self.assertEqual(rp.pick_layer(listing),
                         "ecd9764 SurfaceView[com.re5.recompiled/com.re5.recompiled.GameActivity]@0(BLAST)#65597")
        self.assertEqual(rp.pick_layer("SurfaceView[com.re5.recompiled/a.B](BLAST)#9\n"),
                         "SurfaceView[com.re5.recompiled/a.B](BLAST)#9")

    def test_rotation_from_samples(self):
        sm = [rp.parse_sample(f"S {t} 1 1 1 1 1 1 1 {ro}") for t, ro in ((10, 90), (11, 90), (12, 270), (13, -1),
                                                                         (14, 270), (15, 90))]
        self.assertEqual(rp.rotations_from_samples(sm), [12.0, 15.0])

    def test_step_bins_and_keys(self):
        self.assertEqual(rp.step_bins([(10.2, 845.0), (12.9, 2093.0)], 10.2, 14.0),
                         {10: 845.0, 11: 845.0, 12: 845.0, 13: 2093.0, 14: 2093.0})
        self.assertEqual(rp.counter_key("17000010.devfreq_mif Frequency"), "pf_mif")
        self.assertEqual(rp.counter_key("gpufreq"), "pf_gpu")


class Phases(unittest.TestCase):
    def test_phase_table(self):
        ev = [(100.0 + s, "fps", {"fps": 30.0}) for s in range(0, 20)]
        ev += [(120.0 + s, "fps", {"fps": 40.0 if s < 3 else 33.0}) for s in range(0, 50)]
        ev.append((120.2, "rot", {"orientacao": 2}))
        tl = rp.build_timeline(ev, [], {})
        self.assertEqual(tl[120]["rotacao"], 2)
        tab = rp.phase_table(tl, [120.0], ["fps"])
        by = {r["fase"]: r["fps"] for r in tab}
        self.assertEqual(by["antes"], 30.0)
        self.assertEqual(by["pico"], 40.0)
        self.assertEqual(by["queda"], 33.0)
        self.assertEqual(by["depois"], 33.0)


if __name__ == "__main__":
    unittest.main()
