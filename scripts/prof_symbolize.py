import subprocess,collections,sys
B=chr(92)
path,exe=sys.argv[1],sys.argv[2]
rows=[]
for l in open(path):
    a,c=l.split(); rows.append((int(a,16),int(c)))
tot=sum(c for _,c in rows)
inp="\n".join(hex(a) for a,_ in rows)+"\n"
out=subprocess.run(['addr2line','-f','-C','-e',exe],input=inp,capture_output=True,text=True).stdout.splitlines()
fn=collections.Counter(); fl=collections.Counter()
for i,(a,c) in enumerate(rows):
    fn[out[2*i]]+=c
    f=out[2*i+1].replace(B,'/').split('/')[-1]
    fl[f]+=c
print('amostras:',tot)
print('-- por funcao')
for n,c in fn.most_common(int(sys.argv[3]) if len(sys.argv)>3 else 35): print(f'{100*c/tot:5.1f}%  {n[:80]}')
print('-- por arquivo:linha (top 25)')
for n,c in fl.most_common(25): print(f'{100*c/tot:5.1f}%  {n}')
