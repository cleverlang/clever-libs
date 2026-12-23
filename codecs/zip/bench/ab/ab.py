# ab.py ROUNDS CASES BIN...   CASES e.g. x:tree,o:many,c6:tree   interleaved; min ms, min Mcycles, min Minstr, max-RSS MB
import subprocess,sys,re,os
os.chdir(os.path.dirname(os.path.abspath(__file__)))
rounds=int(sys.argv[1]); cases=sys.argv[2].split(','); bins=sys.argv[3:]
REP={'xtree':8,'xbig':1,'xphoto':4,'xmany':10,'omany':40,'otree':300,'ctree':1,'cbig':1,'cphoto':1,'cmany':1}
def run(b,m,c):
    k=m[0]; r=REP[k+c]
    if b.startswith('r_') and k=='o': r=4
    mode={'x':'extract','o':'open','c':'create'}[k]; f=f"../data/{c}.{'s' if k=='c' else 'd'}.zip"
    a=['/usr/bin/time','-l','./'+b,mode,f,str(r)]
    if k=='c': a+=[m[1:],'/dev/null']
    p=subprocess.run(a,capture_output=True,text=True,timeout=60)
    if p.returncode: return None
    e=p.stderr; g=lambda s:int(re.search(r'(\d+)\s+'+s,e).group(1))
    u=float(re.search(r'([\d.]+) user',e).group(1))
    o=p.stdout.split()
    if o: ms,n=float(o[0]),int(o[1])
    else: ms,n=u*1e3/r,int(e.split()[0])
    return ms,g('cycles elapsed')/1e6/r,g('instructions retired')/1e6/r,g('maximum resident')/1048576,n
for cs in cases:
    m,c=cs.split(':'); best={}
    for _ in range(rounds):
        for b in bins:
            v=run(b,m,c)
            if v: best[b]=[min(x,y) for x,y in zip(best[b],v)] if b in best else list(v)
    for b in bins:
        if b not in best: print(f"{cs:9} {b:10} FAILED"); continue
        v=best[b]; r=best.get(bins[0],v)
        print(f"{cs:9} {b:10} {v[0]:9.3f} ms {v[1]:9.2f} Mcyc {v[2]:9.2f} Mins {v[3]:6.1f} MB {v[4]:>10}  cyc vs {bins[0]}: {r[1]/v[1]:.2f}x")
