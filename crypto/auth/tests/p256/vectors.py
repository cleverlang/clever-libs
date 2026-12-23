"""ECDSA P-256 edge vectors for tests/p256.sh, decided by plain affine arithmetic: small and
special keys and scalars (doublings, cancellations, the identity), R.x in [n, p), and mutations."""
import random
P=2**256-2**224+2**192+2**96-1;N=0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
B=0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B
G=(0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5)
def add(a,b):
    if a is None: return b
    if b is None: return a
    if a[0]==b[0]:
        if (a[1]+b[1])%P==0: return None
        m=(3*a[0]*a[0]-3)*pow(2*a[1],-1,P)
    else: m=(b[1]-a[1])*pow(b[0]-a[0],-1,P)
    x=(m*m-a[0]-b[0])%P; return x,(m*(a[0]-x)-a[1])%P
def mul(k,p):
    r=None
    for c in bin(k%N)[2:]:
        r=add(r,r)
        if c=='1': r=add(r,p)
    return r if k%N else None
def ver(Q,e,r,s):
    if not(0<r<N and 0<s<N): return 0
    w=pow(s,-1,N); R=add(mul(e*w%N,G),mul(r*w%N,Q)); return int(R is not None and R[0]%N==r)
rnd=random.Random(7); out=[]
def emit(Q,e,r,s): out.append((Q,e%2**256,r,s,ver(Q,e,r,s)))
def from_u(d,u1,u2):
    R=add(mul(u1,G),mul(u2*d,G)); r=(R[0]%N) if R else 5
    s=r*pow(u2,-1,N)%N; emit(mul(d,G),u1*s%N,r,s)
sp=[1,2,3,4,5,7,8,15,16,17,31,32,33,63,64,127,128,129,255,256,257,N-1,N-2,N-3,N-127,N-128,N-129,(N+1)//2,(N-1)//2,2**255,2**128,2**64-1]
for d in [1,2,3,5,N-1,N-2,N-3,(N+1)//2,rnd.randrange(N)]:
    for u1 in [0]+rnd.sample(sp,7)+[1,N-1]:
        for u2 in rnd.sample(sp,4)+[1,N-1]: from_u(d,u1,u2)
nx=0; x=N
while nx<12:                       # R.x in [n, p): only accepted through r + n
    x+=1; t=(x**3-3*x+B)%P; y=pow(t,(P+1)//4,P)
    if y*y%P!=t: continue
    u1,u2=rnd.randrange(N),rnd.randrange(1,N); Q=mul(pow(u2,-1,N),add((x,y),mul(N-u1,G))); r=x-N; s=r*pow(u2,-1,N)%N
    emit(Q,u1*s%N,r,s); assert out[-1][4]==1; emit(Q,u1*s%N,r+1,s); nx+=1
for i in range(150):
    d=rnd.randrange(1,N); from_u(d,rnd.randrange(N),rnd.randrange(1,N)); Q,e,r,s,_=out[-1]
    k=i%5
    if k==0: emit(Q,e^(1<<rnd.randrange(256)),r,s)
    elif k==1: emit(Q,e,r^(1<<rnd.randrange(255)),s)
    elif k==2: emit(Q,e,r,N-s)
    elif k==3: emit((Q[0],P-Q[1]),e,r,s)
    else: emit(Q,e,r,s^(1<<rnd.randrange(255)))
Q=mul(9,G)
for r,s in [(0,1),(1,0),(N,1),(1,N),(N-1,N-1),(1,1),(2**256-1,1),(P-N,1),(P-N-1,3)]: emit(Q,77,r,s)
print(f"// {len(out)} vectors, {sum(o[4] for o in out)} valid")
print("static const struct{const char*q,*e,*r,*s;int ok;}V[]={")
for Q,e,r,s,k in out: print('{"04%064x%064x","%064x","%064x","%064x",%d},'%(Q[0],Q[1],e,r,s,k))
print("};")
