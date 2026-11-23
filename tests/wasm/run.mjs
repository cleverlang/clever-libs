// The Wasm side of tests/difftest.py: runs a case file through a clever_utf8 module and
// prints the "i C=code:value:hash" lines tests/c/driver.cpp prints for Clever's C. 64 canary
// bytes before and after each output buffer must be unchanged after every call (a write
// outside `dst` is a failure line, `X=1:0:0`).
//
//   node --no-maglev tests/wasm/run.mjs MODULE.wasm CASES
import { readFileSync } from "node:fs";

const [path, casesPath] = process.argv.slice(2);
const mod = new WebAssembly.Module(readFileSync(path));
const imports = {};
for (const imp of WebAssembly.Module.imports(mod)) {
  imports[imp.module] ??= {};
  imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name}`); };
}
const ex = new WebAssembly.Instance(mod, imports).exports;
const base = Math.ceil(Number(ex.__heap_base.value) / 64) * 64;
const CANARY = 64;
function ensure(bytes) {
  const need = Math.ceil((base + bytes) / 65536) - ex.memory.buffer.byteLength / 65536;
  if (need > 0) ex.memory.grow(need);
}
const fnv = (u8) => {
  let h = 0xcbf29ce484222325n;
  for (let i = 0; i < u8.length; i++) { h ^= BigInt(u8[i]); h = (h * 0x100000001b3n) & 0xffffffffffffffffn; }
  return h;
};
const hex = (h) => h.toString(16).padStart(16, "0");

const all = readFileSync(casesPath);
const dv = new DataView(all.buffer, all.byteOffset, all.byteLength);
const out = [];
let at = 0, idx = 0;
const UNIT = { 1: 2, 5: 2, 12: 2, 2: 4, 6: 4, 13: 4 };
const OUTU = { 3: 2, 4: 4 };
while (at + 12 <= all.length) {
  const op = all[at], opt = all[at + 1];
  const cap = dv.getUint32(at + 4, true), len = dv.getUint32(at + 8, true);
  at += 12;
  const unit = UNIT[op] ?? 1, ou = OUTU[op] ?? 1;
  const inBytes = len * unit, outBytes = cap * ou;
  ensure(inBytes + outBytes + 4 * CANARY + 256);
  const inAt = base + CANARY;
  const outAt = Math.ceil((inAt + inBytes + CANARY) / 16) * 16;
  const mem = new Uint8Array(ex.memory.buffer);
  mem.set(all.subarray(at, at + inBytes), inAt);
  at += inBytes;
  mem.fill(0xA5, outAt - CANARY, outAt);
  mem.fill(0x5A, outAt + outBytes, outAt + outBytes + CANARY);
  const L = BigInt(len), C = BigInt(cap);
  let r = null, line = `${idx++}`;
  switch (op) {
    case 0: r = ex.clever_utf8_validate(inAt, L); break;
    case 1: r = ex.clever_utf16le_validate(inAt, L); break;
    case 2: r = ex.clever_utf32_validate(inAt, L); break;
    case 3: r = ex.clever_utf8_to_utf16le(outAt, C, inAt, L); break;
    case 4: r = ex.clever_utf8_to_utf32(outAt, C, inAt, L); break;
    case 5: r = ex.clever_utf16le_to_utf8(outAt, C, inAt, L); break;
    case 6: r = ex.clever_utf32_to_utf8(outAt, C, inAt, L); break;
    case 7: r = ex.clever_latin1_to_utf8(outAt, C, inAt, L); break;
    case 8: r = ex.clever_utf8_to_latin1(outAt, C, inAt, L); break;
    case 9: r = ex.clever_base64_encode(outAt, C, inAt, L, opt); break;
    case 10: r = ex.clever_base64_decode(outAt, C, inAt, L, opt); break;
    case 11: line += ` C=0:${BigInt.asUintN(64, ex.clever_utf16_len_from_utf8(inAt, L))}:0`; break;
    case 12: line += ` C=0:${BigInt.asUintN(64, ex.clever_utf8_len_from_utf16le(inAt, L))}:0`; break;
    case 13: line += ` C=0:${BigInt.asUintN(64, ex.clever_utf8_len_from_utf32(inAt, L))}:0`; break;
    case 14: line += ` C=0:${BigInt.asUintN(64, ex.clever_utf8_len_from_latin1(inAt, L))}:0`; break;
    case 15:
      line += ` C=0:${ex.clever_base64_encoded_len(L, opt)}:0 D=0:${ex.clever_base64_decoded_len(inAt, L, opt)}:0`;
      break;
  }
  if (r !== null) {
    r = BigInt.asUintN(64, r);
    const m = new Uint8Array(ex.memory.buffer);
    if (r >= 1n << 63n) {
      line += ` C=${(r >> 48n) & 0x7fffn}:${r & 0xffffffffffffn}:0000000000000000`;
    } else {
      const hasOut = op >= 3 && op <= 10;
      line += ` C=0:${r}:${hasOut ? hex(fnv(m.subarray(outAt, outAt + Number(r) * ou))) : "0000000000000000"}`;
    }
    for (let k = 0; k < CANARY; k++) {
      if (m[outAt - CANARY + k] !== 0xA5 || m[outAt + outBytes + k] !== 0x5A) { line += " X=1:0:0"; break; }
    }
  }
  out.push(line);
}
process.stdout.write(out.join("\n") + "\n");
