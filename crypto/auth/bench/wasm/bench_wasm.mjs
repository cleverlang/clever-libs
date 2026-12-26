// Fair 11-round paired WebAssembly benchmark (node --no-maglev):
//   out/dist/clever_auth.wasm (Clever direct emitter) vs out/dist/clever_auth.llvm.wasm (LLVM -O3)
import fs from 'node:fs';
import assert from 'node:assert/strict';

const directPath = process.argv[2];
const llvmPath = process.argv[3];
const rounds = parseInt(process.argv[4] || '11', 10);

async function load(path) {
  const { instance } = await WebAssembly.instantiate(fs.readFileSync(path), {});
  const ex = instance.exports;
  const mem = ex.memory;
  let bump = 65536;
  const alloc = (n) => {
    const a = (bump + 7) & ~7;
    bump = a + n;
    const need = Math.ceil((bump + 65536) / 65536);
    const cur = mem.buffer.byteLength / 65536;
    if (need > cur) mem.grow(need - cur);
    return a;
  };
  const putBytes = (arr) => { const p = alloc(arr.length || 1); new Uint8Array(mem.buffer, p, arr.length).set(arr); return p; };
  const putStr = (s) => putBytes(new TextEncoder().encode(s));
  const hex = (s) => { const o = new Uint8Array(s.length / 2); for (let i = 0; i < o.length; i++) o[i] = parseInt(s.slice(2*i, 2*i+2), 16); return o; };

  // Build exact 140-byte canonical CBOR document programmatically (matching native benchmark structure)
  const cborParts = [
    [0xa4, 0x01, 0xa5, 0x01, 0x02, 0x03, 0x26, 0x20, 0x01, 0x21, 0x58, 0x20],
    Array.from({ length: 32 }, (_, i) => (0x10 + i) & 0xff),
    [0x22, 0x58, 0x20],
    Array.from({ length: 32 }, (_, i) => (0x40 + i) & 0xff),
    [0x02, 0x78, 0x1b, ...new TextEncoder().encode('https://passkey.example.com')],
    [0x03, 0x84, 0x1a, 0x65, 0x53, 0xf1, 0x00, 0x1a, 0x65, 0x53, 0xff, 0x10, 0x26, 0x27],
    [0x04, 0xa2, 0x62, 0x72, 0x70, 0x67, ...new TextEncoder().encode('example'), 0x62, 0x75, 0x76, 0xf5],
  ];
  const cbor = new Uint8Array(cborParts.flat());
  assert.equal(cbor.length, 140);
  const pCbor = putBytes(cbor);

  const tokA1 = 'eyJ0eXAiOiJKV1QiLA0KICJhbGciOiJIUzI1NiJ9.eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ.dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk';
  const keyB64 = 'AyM1SysPpbyDfgZld3umj1qzKObwVMkoqQ-EstJQLr_T-1qS0gZH75aKtMN3Yj0iPS4hcgUuTwjAzZr1Z9CAow';
  const pTokA1 = putStr(tokA1);
  const pKey = alloc(64);
  const klen = ex.clever_auth_b64url_decode(putStr(keyB64), BigInt(keyB64.length), pKey, 64n);
  const pIss = putStr('joe');
  const pEmpty = alloc(1);
  const pPay = alloc(512);
  const pClaims = alloc(40);

  const tokA3 = 'eyJhbGciOiJFUzI1NiJ9.eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ.DtEhU3ljbEg8L38VWAfUAqOyKAM6-Xx-F4GawxaepmXFCgfTjDxw5djxLa8ISlSApmWQxfKTUJqPP3-Kg6NU1Q';
  const pTokA3 = putStr(tokA3);
  const pPub65 = alloc(65);
  new Uint8Array(mem.buffer, pPub65, 1)[0] = 0x04;
  ex.clever_auth_b64url_decode(putStr('f83OJ3D2xF1Bg8vub9tLe1gHMzV76e8Tus9uPHvRVEU'), 43n, pPub65 + 1, 32n);
  ex.clever_auth_b64url_decode(putStr('x_FEzRu9m36HLN_tue659LNpXW6pCyStikYjKIWI5a0'), 43n, pPub65 + 33, 32n);

  const ad = new Uint8Array(37);
  ad[32] = 0x1D; ad[36] = 42;
  const pAd = putBytes(ad);
  const pAdOut = alloc(64);

  return {
    cbor: (it) => { let a = 0n; for (let i = 0; i < it; i++) a += ex.clever_auth_cbor_validate(pCbor, BigInt(cbor.length), 0n); return a; },
    jwtHs: (it) => { let a = 0n; for (let i = 0; i < it; i++) a += ex.clever_auth_jwt_verify_hs256(pTokA1, BigInt(tokA1.length), pKey, klen, 1300819379n, 0n, pIss, 3n, pEmpty, 0n, 1n, pPay, 512n, pClaims, 5n); return a; },
    jwtEs: (it) => { let a = 0n; for (let i = 0; i < it; i++) a += ex.clever_auth_jwt_verify_es256(pTokA3, BigInt(tokA3.length), pPub65, 1300819379n, 0n, pIss, 3n, pEmpty, 0n, 1n, pPay, 512n, pClaims, 5n); return a; },
    waAd: (it) => { let a = 0n; for (let i = 0; i < it; i++) a += ex.clever_auth_webauthn_parse_authdata(pAd, 37n, 0n, pAdOut, 8n); return a; },
  };
}

const direct = await load(directPath);
const llvm = await load(llvmPath);

function med(arr) {
  const s = [...arr].sort((a, b) => a - b);
  return s.length & 1 ? s[s.length >> 1] : 0.5 * (s[(s.length >> 1) - 1] + s[s.length >> 1]);
}

const cases = [
  ['CBOR Validate (140 B)', 'cbor', 20000],
  ['JWT HS256 Verify (Secret CT)', 'jwtHs', 5000],
  ['JWT ES256 Verify (P-256)', 'jwtEs', 200],
  ['WebAuthn AuthData Parse', 'waAd', 50000],
];

console.log(`WebAssembly Paired Benchmark (${rounds} alternating rounds, node --no-maglev)`);
console.log(`${'Workload'.padEnd(30)} ${'Direct (us)'.padStart(14)} ${'LLVM (us)'.padStart(14)} ${'LLVM/Direct'.padStart(13)}`);
console.log('-'.repeat(75));

for (const [label, fn, iters] of cases) {
  assert.equal(direct[fn](5), 0n);
  assert.equal(llvm[fn](5), 0n);
  const dArr = [], lArr = [];
  for (let r = 0; r < rounds; r++) {
    if ((r & 1) === 0) {
      const t0 = process.hrtime.bigint(); direct[fn](iters); const t1 = process.hrtime.bigint();
      const t2 = process.hrtime.bigint(); llvm[fn](iters);   const t3 = process.hrtime.bigint();
      dArr.push(Number(t1 - t0) / (1000 * iters));
      lArr.push(Number(t3 - t2) / (1000 * iters));
    } else {
      const t2 = process.hrtime.bigint(); llvm[fn](iters);   const t3 = process.hrtime.bigint();
      const t0 = process.hrtime.bigint(); direct[fn](iters); const t1 = process.hrtime.bigint();
      dArr.push(Number(t1 - t0) / (1000 * iters));
      lArr.push(Number(t3 - t2) / (1000 * iters));
    }
  }
  const md = med(dArr), ml = med(lArr);
  console.log(`${label.padEnd(30)} ${md.toFixed(3).padStart(11)} us ${ml.toFixed(3).padStart(11)} us ${(md / ml).toFixed(2).padStart(12)}x`);
}
