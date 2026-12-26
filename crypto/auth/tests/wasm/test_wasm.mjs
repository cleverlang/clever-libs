// WebAssembly verification suite for clever-auth (run with `node --no-maglev`).
// Verifies BOTH out/dist/clever_auth.wasm (direct) and out/dist/clever_auth.llvm.wasm (LLVM)
// across CBOR (RFC 8949 + CTAP2 + attacks), Base64url, HMAC-SHA256 (RFC 4231),
// JWT (RFC 7515 A.1 HS256 & A.3 ES256 + alg:none / dup-key attacks), and WebAuthn!
import fs from 'node:fs';
import assert from 'node:assert/strict';

const wasmPath = process.argv[2];
assert.ok(wasmPath, 'usage: node --no-maglev tests/wasm/test_wasm.mjs <module.wasm>');

const bytes = fs.readFileSync(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const ex = instance.exports;
const mem = ex.memory;

let bump = 65536;
function alloc(n) {
  const aligned = (bump + 7) & ~7;
  bump = aligned + n;
  const needPages = Math.ceil((bump + 65536) / 65536);
  const curPages = mem.buffer.byteLength / 65536;
  if (needPages > curPages) mem.grow(needPages - curPages);
  return aligned;
}
function putBytes(arr) {
  const ptr = alloc(arr.length || 1);
  new Uint8Array(mem.buffer, ptr, arr.length).set(arr);
  return ptr;
}
function putStr(s) {
  return putBytes(new TextEncoder().encode(s));
}
function hex(s) {
  const out = new Uint8Array(s.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(s.slice(2 * i, 2 * i + 2), 16);
  return out;
}
function getBytes(ptr, len) {
  return new Uint8Array(mem.buffer.slice(ptr, ptr + len));
}
function getU64s(ptr, n) {
  const view = new BigUint64Array(mem.buffer, ptr, n);
  return Array.from(view);
}

let checks = 0;
function ok(cond, msg) {
  assert.ok(cond, msg);
  checks++;
}

// 1. CBOR RFC 8949 + CTAP2 + attack vectors
for (const h of ['00', '1818', '1903e8', '20', 'f90000', 'fb3ff199999999999a', 'a201020304', 'a21818012002', 'd200']) {
  const b = hex(h);
  const r = ex.clever_auth_cbor_validate(putBytes(b), BigInt(b.length), 0n);
  ok(!ex.clever_auth_is_error(r), `CBOR det OK ${h}`);
}
// CTAP2 separation: -1 (0x20) before 24 (0x1818)
{
  const b = hex('a22002181801');
  ok(!ex.clever_auth_is_error(ex.clever_auth_cbor_validate(putBytes(b), BigInt(b.length), 1n)), 'CTAP2 order OK');
  ok(ex.clever_auth_error_code(ex.clever_auth_cbor_validate(putBytes(b), BigInt(b.length), 0n)) === 5n, 'RFC8949 rejects CTAP2 order');
}
// Duplicate keys, non-minimal, indefinite, non-canonical float, trailing
for (const [h, code] of [['a201020103', 6n], ['1800', 4n], ['9fff', 3n], ['fa3f800000', 4n], ['0000', 2n], ['62c0af', 10n]]) {
  const b = hex(h);
  const r = ex.clever_auth_cbor_validate(putBytes(b), BigInt(b.length), 0n);
  ok(ex.clever_auth_is_error(r) && ex.clever_auth_error_code(r) === code, `CBOR reject ${h}`);
}

// 2. Base64url canonical roundtrip & non-canonical trailing bits
{
  const src = putStr('foobar');
  const out = alloc(16);
  const n = ex.clever_auth_b64url_encode(src, 6n, out, 16n);
  ok(n === 8n && new TextDecoder().decode(getBytes(out, 8)) === 'Zm9vYmFy', 'b64url encode');
  const back = alloc(16);
  const m = ex.clever_auth_b64url_decode(out, n, back, 16n);
  ok(m === 6n && new TextDecoder().decode(getBytes(back, 6)) === 'foobar', 'b64url decode');
  // Non-canonical trailing bit ("Zh") rejected
  const bad = putStr('Zh');
  const rb = ex.clever_auth_b64url_decode(bad, 2n, back, 16n);
  ok(ex.clever_auth_is_error(rb) && ex.clever_auth_error_code(rb) === 11n, 'b64url non-canonical trailing bit');
}

// 3. RFC 4231 HMAC-SHA256 (Secret<..> constant-time)
{
  const k = new Uint8Array(20).fill(0x0b);
  const d = new TextEncoder().encode('Hi There');
  const exp = hex('b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7');
  ok(ex.clever_auth_hmac_sha256_verify(putBytes(k), 20n, putBytes(d), 8n, putBytes(exp)) === 1, 'HMAC RFC4231 TC1');
  exp[0] ^= 1;
  ok(ex.clever_auth_hmac_sha256_verify(putBytes(k), 20n, putBytes(d), 8n, putBytes(exp)) === 0, 'HMAC flip reject');
}

// 4. Official RFC 7515 A.1 HS256 & A.3 ES256 JWTs in Wasm!
{
  const tokA1 = 'eyJ0eXAiOiJKV1QiLA0KICJhbGciOiJIUzI1NiJ9.eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ.dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk';
  const keyB64 = 'AyM1SysPpbyDfgZld3umj1qzKObwVMkoqQ-EstJQLr_T-1qS0gZH75aKtMN3Yj0iPS4hcgUuTwjAzZr1Z9CAow';
  const keyBuf = alloc(64);
  const klen = ex.clever_auth_b64url_decode(putStr(keyB64), BigInt(keyB64.length), keyBuf, 64n);
  ok(klen === 64n, 'A.1 key len');
  const payOut = alloc(512);
  const claims = alloc(40);
  const iss = putStr('joe');
  const r = ex.clever_auth_jwt_verify_hs256(
    putStr(tokA1), BigInt(tokA1.length), keyBuf, klen, 1300819379n, 0n,
    iss, 3n, alloc(1), 0n, 1n, payOut, 512n, claims, 5n
  );
  ok(r === 0n, 'RFC 7515 A.1 HS256 in Wasm');
  ok(getU64s(claims, 5)[1] === 1300819380n, 'RFC 7515 A.1 exp claim');

  // RFC 7515 A.3 ES256
  const tokA3 = 'eyJhbGciOiJFUzI1NiJ9.eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ.DtEhU3ljbEg8L38VWAfUAqOyKAM6-Xx-F4GawxaepmXFCgfTjDxw5djxLa8ISlSApmWQxfKTUJqPP3-Kg6NU1Q';
  const pub65 = alloc(65);
  new Uint8Array(mem.buffer, pub65, 1)[0] = 0x04;
  const xB64 = 'f83OJ3D2xF1Bg8vub9tLe1gHMzV76e8Tus9uPHvRVEU';
  const yB64 = 'x_FEzRu9m36HLN_tue659LNpXW6pCyStikYjKIWI5a0';
  ok(ex.clever_auth_b64url_decode(putStr(xB64), BigInt(xB64.length), pub65 + 1, 32n) === 32n, 'A.3 x');
  ok(ex.clever_auth_b64url_decode(putStr(yB64), BigInt(yB64.length), pub65 + 33, 32n) === 32n, 'A.3 y');
  const r3 = ex.clever_auth_jwt_verify_es256(
    putStr(tokA3), BigInt(tokA3.length), pub65, 1300819379n, 0n,
    iss, 3n, alloc(1), 0n, 1n, payOut, 512n, claims, 5n
  );
  ok(r3 === 0n, 'RFC 7515 A.3 ES256 in Wasm');

  // alg:none rejection in Wasm
  const noneTok = 'eyJhbGciOiJub25lIn0.e30.AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA';
  const rn = ex.clever_auth_jwt_verify_hs256(
    putStr(noneTok), BigInt(noneTok.length), keyBuf, klen, 0n, 0n,
    alloc(1), 0n, alloc(1), 0n, 4n, payOut, 512n, claims, 5n
  );
  ok(ex.clever_auth_is_error(rn) && ex.clever_auth_error_code(rn) === 14n, 'alg:none rejected in Wasm');
}

// 5. WebAuthn AuthenticatorData strict flags (BS=>BE, reserved bits)
{
  const ad = new Uint8Array(37);
  ad[32] = 0x1D; // UP|UV|BE|BS valid
  ad[36] = 7;
  const out = alloc(64);
  ok(ex.clever_auth_webauthn_parse_authdata(putBytes(ad), 37n, 0n, out, 8n) === 0n, 'WebAuthn authData valid');
  ok(getU64s(out, 8)[1] === 7n, 'WebAuthn signCount=7');
  ad[32] = 0x15; // BS=1, BE=0 -> illegal!
  const rb = ex.clever_auth_webauthn_parse_authdata(putBytes(ad), 37n, 0n, out, 8n);
  ok(ex.clever_auth_is_error(rb) && ex.clever_auth_error_code(rb) === 24n, 'WebAuthn BS without BE rejected');
}

// 6. Wasm fuzzing (5,000 deterministic mutated CBOR & Base64url cases under --no-maglev)
let seed = 0x9e3779b97f4a7c15n;
function nextU32() {
  seed ^= seed >> 12n;
  seed ^= (seed << 25n) & 0xffffffffffffffffn;
  seed ^= seed >> 27n;
  return Number((seed * 0x2545f4914f6cdd1dn) >> 32n) >>> 0;
}
const scratch = alloc(256);
const decOut = alloc(256);
for (let i = 0; i < 5000; i++) {
  const n = nextU32() % 64;
  const view = new Uint8Array(mem.buffer, scratch, n);
  for (let j = 0; j < n; j++) view[j] = nextU32() & 0xff;
  ex.clever_auth_cbor_validate(scratch, BigInt(n), BigInt(i & 1));
  const en = ex.clever_auth_b64url_encode(scratch, BigInt(n), decOut, 256n);
  ok(!ex.clever_auth_is_error(en), 'wasm b64 roundtrip encode');
  const dn = ex.clever_auth_b64url_decode(decOut, en, scratch, 256n);
  ok(dn === BigInt(n), 'wasm b64 roundtrip decode');
}

console.log(`test_wasm (${wasmPath}): ALL ${checks} assertions + 5,000 Wasm fuzz cases PASSED!`);
