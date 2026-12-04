"""Parsers do scripts/android_bench/sweep_total.py (a coleta em si precisa do aparelho)."""
import importlib.util
import os

ROOT = os.path.join(os.path.dirname(__file__), "..", "..")
spec = importlib.util.spec_from_file_location("sweep_total", os.path.join(ROOT, "scripts", "android_bench", "sweep_total.py"))
sw = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sw)


def test_fps_log_e_resumo():
    ls = ["RE5_INPUT_SCRIPT: Present"]
    for i in range(12):
        ls.append(f"I d3d9: fps {20 + i}.0 (Present {i}) thunks 1 d3d9 2 draws 3000 heap 1 dispatch 1 lock_ms 1.5 "
                  f"d3d9_ms 80.0 present_ms 300.0 query 10 query_false 4")
    s = sw.fps_summary(sw.parse_fps_log("\n".join(ls)))
    assert s["n"] == 7 and s["pico"] == 31.0 and s["present_ms"] == 300.0


def test_apiprof_e_memcpy():
    t = ("I apiprof   kernel32.dll!WaitForSingleObject ms/s 120.50 chamadas/s 900 us/chamada 133.9\n"
         "I apiprof   IDirect3DDevice9::DrawPrimitive ms/s 30.00 chamadas/s 3000 us/chamada 10.0\n"
         "I memcpyprof: ret=0x00587A10 chamadas=5 bytes=500 medio=100 max=200 ms=1.50\n"
         "I memcpyprof: ret=0x00587A10 chamadas=9 bytes=900 medio=100 max=200 ms=2.50\n")
    a = sw.parse_apiprof(t)
    assert a[0][0].endswith("WaitForSingleObject") and a[0][1] == 120.5
    m = sw.parse_memcpyprof(t)
    assert len(m) == 1 and m[0][1] == 9


def test_threads_e_samples():
    a = sw.parse_thread_snapshot("T|10|re5-main|1000000000 500000000 20|voluntary_ctxt_switches: 5 nonvoluntary_ctxt_switches: 1 |100 20 6")
    b = sw.parse_thread_snapshot("T|10|re5-main|2000000000 700000000 30|voluntary_ctxt_switches: 15 nonvoluntary_ctxt_switches: 3 |200 40 6")
    r = sw.thread_deltas(a, b, 2.0)[0]
    assert r[0] == "re5-main" and round(r[2]) == 50 and round(r[3]) == 10 and r[4] == 6 and r[5] == 1
    s = sw.parse_samples("S|1.0|/sys/kernel/gpu/gpu_busy=62%|/x/y=abc|/c/f=2400000")
    assert s["/sys/kernel/gpu/gpu_busy"] == [62.0] and "/x/y" not in s


def test_surfaceflinger():
    txt = "16666666\n" + "\n".join(f"{i * 33_000_000} {i * 33_000_000 + 1000} {i * 33_000_000 - 500}" for i in range(1, 60)) + \
          "\n0 9223372036854775807 0"
    per, rows = sw.parse_sf_latency(txt)
    assert per == 16666666 and len(rows) == 59
    s = sw.sf_summary(rows)
    assert round(s["iv_p50"]) == 33 and s["acima_50ms"] == 0


def test_bucket_e_csv():
    assert sw.bucket("/x/libre5.so", "L_00587840").startswith("codigo gerado")
    assert sw.bucket("/apex/libc.so", "memmove").startswith("libc")
    assert sw.bucket("[kernel.kallsyms]", "futex_wait").startswith("kernel")
    rows = sw.parse_report_csv("x\nOverhead,Command,Pid,Tid,Shared Object,Symbol\n12.5%,re5-main,1,2,libre5.so,L_1\n")
    assert rows[0]["Tid"] == "2" and sw.pct(rows[0]["Overhead"]) == 12.5


def test_sf_layer_names():
    t = ("RequestedLayerState{Leaf:0:0#6 parentId=5}"+chr(10)+
         "RequestedLayerState{SurfaceView[com.re5.recompiled/com.re5.recompiled.GameActivity](BLAST)#900 parentId=800}"+chr(10))
    n = sw.sf_layer_names(t)
    assert n[0].endswith("(BLAST)#900") and n[1].endswith("(BLAST)")
