// The wasm side of tests/difftest.py: each case of a case file decoded and re-encoded by the
// module, "i C=r:hash K=ok" per case as tests/c/driver.cpp prints it. 64 canary bytes around
// every buffer the module writes must be unchanged. `--smoke`: a few fixed calls instead.
//   node run.mjs MODULE.wasm CASES | node run.mjs MODULE.wasm --smoke
import { readFileSync } from "node:fs";
const [path, arg] = process.argv.slice(2);
const mod = new WebAssembly.Module(readFileSync(path));
if (WebAssembly.Module.imports(mod).length) throw new Error("the module has imports");
const ex = new WebAssembly.Instance(mod, {}).exports;
const base = Math.ceil(Number(ex.__heap_base.value) / 64) * 64;
const C = 64;
function ensure(end) { const need = Math.ceil(end / 65536) - ex.memory.buffer.byteLength / 65536; if (need > 0) ex.memory.grow(need); }
const fnv = (u8) => { let h = 0xcbf29ce484222325n; for (const b of u8) { h ^= BigInt(b); h = (h * 0x100000001b3n) & 0xffffffffffffffffn; } return h.toString(16).padStart(16, "0"); };
const big = (x) => BigInt.asUintN(64, x);
const isErr = (x) => big(x) >> 63n === 1n;
const code = (x) => Number((big(x) >> 48n) & 0x7fffn);
const NAMES = ["TestAll", "LogBatch", "Envelope", "AddressBook", "AddressBookLite", "Nothing"];
const al = (x) => Math.ceil(x / 16) * 16;

function canon(ty, bytes) {
  const n = bytes.length, N = BigInt(n), name = NAMES[ty];
  const words = Number(big(ex["clever_proto_arena_bound_" + name](N)));
  const src = base, arena = al(src + n + C), out = al(arena + 8 * words + C), cap = 11 * n + 64; // (an int32 of 1 byte may become 10)
  ensure(out + cap + C);
  let m = new Uint8Array(ex.memory.buffer);
  m.set(bytes, src);
  m.fill(0xA5, arena - 1, arena); m.fill(0xA5, arena + 8 * words, arena + 8 * words + 16);
  m.fill(0x5A, out - 8, out); m.fill(0x5A, out + cap, out + cap + C);
  const r = ex["clever_proto_decode_" + name](src, N, arena, BigInt(words));
  if (isErr(r)) return [-1000 - code(r), null];
  const s = ex["clever_proto_encode_" + name](out, BigInt(cap), src, N, arena, big(r), 1n);
  m = new Uint8Array(ex.memory.buffer);
  for (let i = 0; i < 16; i++) if (m[arena + 8 * words + i] !== 0xA5) return [-4000, null];
  for (let i = 0; i < 8; i++) if (m[out - 8 + i] !== 0x5A) return [-4001, null];
  for (let i = 0; i < C; i++) if (m[out + cap + i] !== 0x5A) return [-4002, null];
  if (isErr(s)) return [-2000 - code(s), null];
  return [cap - Number(s), m.slice(out + Number(s), out + cap)];
}

if (arg === "--smoke") {
  const eq = (a, b, w) => { if (a !== b) { console.error(`smoke: ${w}: ${a} != ${b}`); process.exit(1); } };
  const hex = (s) => Uint8Array.from(s.match(/../g) ?? [], (x) => parseInt(x, 16));
  const tx = (u) => Buffer.from(u).toString("hex");
  eq(canon(3, hex("0a0a0a0341646110"))[0], -1001, "truncated");
  eq(tx(canon(3, hex("0a070a034164611007"))[1]), "0a070a034164611007", "AddressBook");
  eq(tx(canon(0, hex("fa0102" + "0102" + "f80103"))[1]), "fa0103010203", "packed and unpacked merge");
  eq(canon(0, hex("08ffffffffffffffffffff01"))[0], -1002, "an 11-byte varint");
  eq(canon(0, hex("0000"))[0], -1003, "tag 0");
  eq(canon(0, hex("7201ff"))[0], -1005, "bad UTF-8");
  let b = ""; for (let d = 0; d < 101; d++) { const n = b.length / 2; b = "da01" + (n < 128 ? n.toString(16).padStart(2, "0") : ((n & 127) | 128).toString(16).padStart(2, "0") + (n >> 7).toString(16).padStart(2, "0")) + b; }
  eq(canon(0, hex(b))[0], -1006, "101 nested messages");
  eq(ex.clever_proto_zigzag32(-1), 1, "zigzag32"); eq(big(ex.clever_proto_unzigzag64(1n)), (1n << 64n) - 1n, "unzigzag64");
  eq(big(ex.clever_proto_varint_size((1n << 63n))), 10n, "varint_size");
  console.log(`wasm smoke: ok (${WebAssembly.Module.exports(mod).length} exports, 0 imports)`);
} else {
  const all = readFileSync(arg), dv = new DataView(all.buffer, all.byteOffset, all.byteLength), lines = [];
  for (let at = 0, i = 0; at + 8 <= all.length; i++) {
    const n = dv.getUint32(at + 4, true);
    const [r, u] = canon(all[at], all.subarray(at + 8, at + 8 + n));
    lines.push(`${i} C=${r}:${u ? fnv(u) : "0000000000000000"} K=${r <= -2000 ? "wasm" + r : "ok"}`);
    at += 8 + n;
  }
  process.stdout.write(lines.join("\n") + "\n");
}
