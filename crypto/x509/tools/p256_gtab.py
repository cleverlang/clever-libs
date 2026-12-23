# Prints src/p256.clvr's G_ODD table: (2 i + 1) G for i < 32 on P-256, affine, in Montgomery form
# (x R mod p, R = 2^256), checked against 3G of SEC 2 test data. Usage: python3 -I tools/p256_gtab.py
p=0xffffffff00000001000000000000000000000000ffffffffffffffffffffffff
n=0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551
a=p-3
Gx=0x6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296
Gy=0x4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5
def add(P,Q):
    if P is None: return Q
    if Q is None: return P
    (x1,y1),(x2,y2)=P,Q
    if x1==x2:
        if (y1+y2)%p==0: return None
        l=(3*x1*x1+a)*pow(2*y1,-1,p)%p
    else: l=(y2-y1)*pow(x2-x1,-1,p)%p
    x3=(l*l-x1-x2)%p; return (x3,(l*(x1-x3)-y1)%p)
G=(Gx,Gy); G2=add(G,G); T=[G]
for i in range(31): T.append(add(T[-1],G2))
assert T[1][0]==0x5ecbe4d1a6330a44c8f7ef951d4bf165e6c6b721efada985fb41661bc6e7fd6c  # 3G
R=1<<256
def limbs(v): return [(v>>(64*i))&(2**64-1) for i in range(4)]
out=[]
for (x,y) in T: out+=limbs(x*R%p)+limbs(y*R%p)
print("// (2 i + 1) G for i < 32 (affine, Montgomery form x R mod p, R = 2^256): x then y, four")
print("// little-endian limbs each (tools/p256_gtab.py)")
print("private const G_ODD: Array<U64, 256> = [")
for i in range(0,256,4): print("  "+", ".join("0x%016xu64"%v for v in out[i:i+4])+(","if i<252 else "]"))
