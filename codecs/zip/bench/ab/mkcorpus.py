import os,sys,zipfile
out,root,drv=sys.argv[1:4]
def w(name,files,comp=0,lvl=None):
    with zipfile.ZipFile(f"{out}/{name}","w",comp,compresslevel=lvl) as z:
        for n,d in files:
            zi=zipfile.ZipInfo(n,(2024,1,1,0,0,0)); zi.compress_type=comp; zi.external_attr=0o644<<16
            z.writestr(zi,d,compresslevel=lvl)
def rd(p): return open(p,"rb").read()
tree=[]
for d,ds,fs in os.walk(root):
    ds[:]=sorted(x for x in ds if x not in('.git','dist','out','node_modules'))
    for f in sorted(fs):
        p=os.path.join(d,f)
        if os.path.islink(p): continue
        s=os.path.getsize(p)
        if 200<=s<=24000: tree.append((os.path.relpath(p,root),rd(p)))
tree=tree[:2500]
S=drv+"/data/silesia/"
big=[(n,rd(S+n)) for n in("dickens","ooffice","osdb","xml","x-ray","reymont","samba")]
D="/Users/betterclever/projects/clever/bench-clevertools/data/"
photo=[(n,rd(D+n)) for n in("aerial-4k.jpg","photo-1080p.jpg","ui-1080p.jpg","beachball.png")]
many=[(f"dir{i%97}/sub{i%13}/file-{i:06d}.txt",(b"entry %d\n"%i)*(i%5+1)) for i in range(16000)]
for n,f in(("tree",tree),("big",big),("photo",photo),("many",many)):
    w(n+".s.zip",f); w(n+".d.zip",f,8,6)
    print(n,len(f),sum(len(d) for _,d in f),os.path.getsize(f"{out}/{n}.d.zip"))
