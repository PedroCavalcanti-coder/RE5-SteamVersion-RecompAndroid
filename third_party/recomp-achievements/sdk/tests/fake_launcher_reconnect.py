"""Stands in for RecompLauncher, badly: drops the game's connection once, then stops reading
for two seconds. Checks the game reconnects, resends and never stalls."""
import json, os, socket, subprocess, sys, tempfile, threading, time

exe = sys.argv[1]
session = os.path.join(tempfile.mkdtemp(), "rl.sock")
srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
srv.bind(session); srv.listen(2)
conns = []

def serve():
    for n in range(2):
        c, _ = srv.accept()
        got = []
        conns.append(got)
        f = c.makefile("rwb")
        for raw in f:
            m = json.loads(raw)
            got.append(m)
            if m["t"] == "hello":
                f.write(b'{"t":"quiet"}\n'); f.flush()
            if m.get("name") == "drop_me":
                break
            if m.get("name") == "go_slow":
                time.sleep(2)
        f.close(); c.close()

t = threading.Thread(target=serve, daemon=True); t.start()
out = subprocess.run([exe], env=dict(os.environ, RL_SESSION=session), capture_output=True, text=True, timeout=60)
t.join(3)
print("recomp printed:", out.stdout.strip().replace("\n", " "))
first = [m.get("name", m["t"]) for m in conns[0]] if conns else []
second = [m.get("name", m["t"]) for m in conns[1]] if len(conns) > 1 else []
slow = [x for x in second if x[:4].isdigit()]
slowest = float(out.stdout.split("slowest_ms=")[1].split()[0]) if "slowest_ms=" in out.stdout else 1e9
print("first connection: ", first)
print("second connection:", second[:4], "...", len(slow), "big events ...", second[-1:] )
ok = (first == ["hello", "drop_me"]
      and "reconnected=1" in out.stdout
      and second[:3] == ["hello", "while_away", "go_slow"]
      and slow == ["%04d" % i + "_" + "x" * 592 for i in range(1500)]
      and second[-1] == "last"
      and slowest < 50)
print("PASS" if ok else "FAIL"); sys.exit(0 if ok else 1)
