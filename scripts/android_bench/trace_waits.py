#!/usr/bin/env python3
"""Quem acorda cada thread do jogo num trace do perfetto (sweep_total.py, passe trace).

Para cada thread escolhida, soma o tempo dormindo (S/D) agrupado por QUEM a acordou (waker_utid), e mostra a
distribuicao das duracoes. Uso: trace_waits.py <sweep.pftrace> [nome_da_thread ...]  (padrao: re5-main, g00457C60)
"""
import sys
from perfetto.trace_processor import TraceProcessor

tr = sys.argv[1]
names = sys.argv[2:] or ["re5-main", "g00457C60"]
tp = TraceProcessor(file_path=tr)
procs = [r.upid for r in tp.query("select upid from process where name like '%re5%' and upid in (select upid from thread group by upid having count(*) > 20)")]
if not procs:
    sys.exit("processo do jogo nao achado")
up = procs[0]
tot = list(tp.query("select min(ts) a, max(ts+dur) b from thread_state"))[0]
span = (tot.b - tot.a) / 1e9
print(f"processo upid {up}; janela {span:.1f} s")
for nm in names:
    th = list(tp.query(f"select utid, tid from thread where upid={up} and name='{nm}' order by (select sum(dur) from thread_state s where s.utid=thread.utid) desc limit 1"))
    if not th:
        print(f"\n{nm}: nao achada")
        continue
    ut = th[0].utid
    q = tp.query(f"""
      with st as (select ts, dur, state, waker_utid, lag(state) over (order by ts) pst, lag(dur) over (order by ts) pdur
                  from thread_state where utid={ut})
      select ifnull(wt.name,'?') waker, ifnull(wt.tid,0) wtid, count(*) n, sum(pdur)/1e6 sleep_ms, avg(pdur)/1e3 avg_us, max(pdur)/1e6 max_ms
      from st left join thread wt on wt.utid = st.waker_utid
      where st.state in ('R','R+') and st.pst in ('S','D') group by waker order by sleep_ms desc limit 14""")
    tot_s = list(tp.query(f"select sum(dur)/1e6 ms from thread_state where utid={ut} and state in ('S','D')"))[0].ms
    run = list(tp.query(f"select sum(dur)/1e6 ms from thread_state where utid={ut} and state='Running'"))[0].ms
    print(f"\n== {nm} (tid {th[0].tid}): dormiu {tot_s:.0f} ms ({100*tot_s/1000/span:.0f}%), executou {run:.0f} ms ({100*run/1000/span:.0f}%)")
    print(f"{'acordada por':<24}{'vezes':>8}{'dormiu ms':>11}{'medio us':>10}{'max ms':>9}")
    for r in q:
        print(f"{r.waker:<24}{r.n:>8}{r.sleep_ms:>11.0f}{r.avg_us:>10.0f}{r.max_ms:>9.1f}")
