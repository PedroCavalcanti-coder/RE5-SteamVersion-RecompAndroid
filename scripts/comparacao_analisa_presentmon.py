import csv, statistics as st, sys
def load(p):
    rows=[]
    with open(p,encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            try: rows.append({k:float(r[k]) for k in ('MsBetweenPresents','MsCPUBusy','MsCPUWait','MsGPUTime','MsGPUBusy','MsGPUWait','TimeInMs') if r.get(k) not in (None,'NA','')} | {'t':float(r['CPUStartTimeInMs']) if r['CPUStartTimeInMs']!='NA' else None})
            except Exception: pass
    return rows
def pct(v,q):
    v=sorted(v); return v[min(len(v)-1,int(q*len(v)))]
for p in sys.argv[1:]:
    r=load(p); mb=[x['MsBetweenPresents'] for x in r if 'MsBetweenPresents' in x]
    tot=sum(mb)/1000
    fps=len(mb)/tot
    # fps por janela de 1 s
    acc=0; n=0; sec=[]
    for m in mb:
        acc+=m; n+=1
        if acc>=1000: sec.append(n*1000/acc); acc=0; n=0
    print(p); print(f"  quadros {len(mb)} em {tot:.1f}s  fps medio {fps:.1f}  fps/s: mediana {st.median(sec):.1f} p10 {pct(sec,.1):.1f} p90 {pct(sec,.9):.1f} max {max(sec):.1f}")
    print(f"  ms/quadro: media {st.mean(mb):.2f} mediana {st.median(mb):.2f} p95 {pct(mb,.95):.2f} p99 {pct(mb,.99):.2f}")
    for k in ('MsCPUBusy','MsCPUWait','MsGPUBusy','MsGPUWait','MsGPUTime'):
        v=[x[k] for x in r if k in x]
        if v: print(f"  {k:10s} media {st.mean(v):6.2f} mediana {st.median(v):6.2f} p95 {pct(v,.95):6.2f} (n={len(v)})")
