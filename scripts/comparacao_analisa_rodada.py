import csv, collections, statistics as st, sys
F=lambda x: float(str(x).replace(',','.'))
def rd(p):
    try: return list(csv.DictReader(open(p,encoding='utf-8-sig')))
    except Exception: return []
def run(d, n):
    print('=====',d)
    th=collections.defaultdict(list); wait=collections.defaultdict(collections.Counter)
    for r in rd(d+'/threads.csv'):
        th[r['tid']].append(F(r['cpu_pct']))
    rows=sorted(((sum(v)/n,max(v),len(v),t) for t,v in th.items()),reverse=True)
    print('threads (media %/1 nucleo, max, amostras ativas):'); 
    for m,mx,k,t in rows[:8]: print(f'  {t:>8} {m:6.1f} {mx:6.1f} {k}')
    print('  soma threads', round(sum(r[0] for r in rows),1), '| ativas>5%:', sum(1 for r in rows if r[0]>5))
    p=rd(d+'/proc.csv')[1:]
    print('processo: cpu%/1nucleo', round(st.mean(F(x['cpu_pct_1nucleo']) for x in p),1),'user',round(st.mean(F(x['user_pct']) for x in p),1),'kernel',round(st.mean(F(x['kernel_pct']) for x in p),1),
          '| ws MB',int(p[-1]['working_set'])//2**20,'priv MB',int(p[-1]['private_bytes'])//2**20,'threads',p[-1]['threads'],'handles',p[-1]['handles'])
    c=rd(d+'/proc_cim.csv')
    if c: print('  page faults/s',round(st.mean(F(x['page_faults_s']) for x in c)),'io leit B/s',round(st.mean(F(x['io_read_b_s']) for x in c)))
    s=rd(d+'/sys.csv'); print('sistema: ctx/s',round(st.mean(F(x['ctx_switches_s']) for x in s)),'fila',round(st.mean(F(x['fila_cpu']) for x in s),1),'mem livre MB',round(st.mean(F(x['mem_livre_mb']) for x in s)))
    g=collections.defaultdict(list)
    for r in rd(d+'/gpu_motor.csv'): g[r['motor']].append(F(r['util_pct']))
    print('gpu motor (uso medio nas amostras ativas, n):',{k:(round(st.mean(v),1),len(v)) for k,v in g.items()})
    gm=rd(d+'/gpu_mem.csv')
    if gm: print('gpu mem MB dedicada',int(F(gm[-1]['dedicada_b']))//2**20,'compart',int(F(gm[-1]['compartilhada_b']))//2**20)
    nu=collections.defaultdict(list)
    for r in rd(d+'/nucleos.csv'): nu[r['nucleo']].append(F(r['uso_pct']))
    print('nucleos uso% medio:',{k:round(st.mean(v)) for k,v in sorted(nu.items(), key=lambda kv:int(kv[0].split(',')[1]))})
    ut=[F(r['utility_pct']) for r in rd(d+'/nucleos.csv')]
    print('uso total medio dos 16 nucleos %:', round(st.mean(F(r['uso_pct']) for r in rd(d+'/nucleos.csv')),1))
for d in sys.argv[1:]: run(d,120)
