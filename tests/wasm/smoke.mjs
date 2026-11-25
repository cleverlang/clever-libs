// The in-memory database in WebAssembly, against a JavaScript Map: node smoke.mjs MODULE.wasm
// The module must have no imports; the host owns every buffer (placed after __heap_base).
import { readFileSync } from "node:fs";

const mod = new WebAssembly.Module(readFileSync(process.argv[2]));
const imports = WebAssembly.Module.imports(mod);
if (imports.length !== 0) throw new Error(`imports: ${JSON.stringify(imports)}`);
const x = new WebAssembly.Instance(mod, {}).exports;
const mem = x.memory;
let top = Number(x.__heap_base?.value ?? 1 << 20);
top = (top + 63) & ~63;
const alloc = (n) => {
  const p = top;
  top = (top + Number(n) + 63) & ~63;
  if (top > mem.buffer.byteLength) mem.grow(Math.ceil((top - mem.buffer.byteLength) / 65536));
  return p;
};
const u = (r) => BigInt.asUintN(64, r);
const ERR = 0xffffffffffffff00n, NOT_FOUND = 0xffffffffffffff01n;

const PAGES = 4096n;
const ctlW = u(x.clever_db_ctl_words(PAGES, PAGES));
const cacheB = u(x.clever_db_cache_bytes(PAGES));
// 64-bit integers where the wasm ABI takes size_t lengths, 32-bit pointers
const ctl = alloc(ctlW * 8n), cache = alloc(cacheB), wal = alloc(4096), kbuf = alloc(1024), vbuf = alloc(1024);
const cur = alloc(48 * 8), out = alloc(256 * 8), marks = alloc(PAGES * 8n), kbuf2 = alloc(1024);
const bytes = () => new Uint8Array(mem.buffer);
const enc = new TextEncoder();
const set = (p, a) => { bytes().set(a, p); return BigInt(a.length); };

const C = [ctl, ctlW], M = [cache, cacheB], W = [wal, 4096n];
let checks = 0;
const eq = (a, b, what) => { checks++; if (a !== b) throw new Error(`${what}: ${a} instead of ${b}`); };

eq(u(x.clever_db_crc32c(kbuf, set(kbuf, enc.encode("123456789")))), 0xe3069283n, "crc32c check value");
eq(u(x.clever_db_mem_open(...C, ...M, PAGES, PAGES)), 0n, "open");

let seed = 12345;
const rnd = (n) => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return Math.floor((seed / 4294967296) * n); };
const model = new Map();
const get = (k, snap = 0n) => {
  const r = u(x.clever_db_get(...C, ...M, snap, kbuf, set(kbuf, enc.encode(k))));
  if (r === NOT_FOUND) return undefined;
  if (r >= ERR) throw new Error(`get: ${r.toString(16)}`);
  const at = Number(r >> 16n), n = Number(r & 0xffffn);
  return new TextDecoder().decode(bytes().slice(cache + at, cache + at + n));
};
const scan = (snap, lo, hi) => {
  eq(u(x.clever_db_scan_seek(...C, ...M, cur, 48n, snap, kbuf, set(kbuf, enc.encode(lo)))), 0n, "seek");
  const rows = [];
  for (;;) {
    const r = u(x.clever_db_scan_batch(...C, ...M, cur, 48n, kbuf2, set(kbuf2, enc.encode(hi)), out, 256n));
    if (r === NOT_FOUND) return rows;
    if (r >= ERR) throw new Error(`scan: ${r.toString(16)}`);
    const v = new BigUint64Array(mem.buffer, out, 256);
    for (let j = 0; j < Number(r); j++) {
      const s = (w) => new TextDecoder().decode(bytes().slice(cache + Number(w >> 16n), cache + Number((w >> 16n) + (w & 0xffffn))));
      rows.push([s(v[2 * j]), s(v[2 * j + 1])]);
    }
  }
};
const compare = (rows, m, lo, hi, what) => {
  const want = [...m].filter(([k]) => k >= lo && (hi === "" || k < hi)).sort((a, b) => (a[0] < b[0] ? -1 : 1));
  eq(rows.length, want.length, `${what}: rows`);
  for (let i = 0; i < rows.length; i++) { eq(rows[i][0], want[i][0], `${what} key`); eq(rows[i][1], want[i][1], `${what} value`); }
};

let snap = 0n, snapModel = null;
for (let t = 0; t < 600; t++) {
  eq(u(x.clever_db_begin_write(...C, ...W)), 0n, "begin");
  const work = new Map(model);
  for (let i = 0; i < 30; i++) {
    const k = "key" + String(rnd(3000)).padStart(rnd(2) ? 6 : 1, "0");
    if (rnd(3) === 0) {
      const r = u(x.clever_db_delete(...C, ...M, ...W, kbuf, set(kbuf, enc.encode(k))));
      eq(r, work.delete(k) ? 1n : 0n, "delete");
    } else {
      const v = "v".repeat(rnd(200)) + t;
      const r = u(x.clever_db_put(...C, ...M, ...W, kbuf, set(kbuf, enc.encode(k)), vbuf, set(vbuf, enc.encode(v))));
      eq(r, work.has(k) ? 1n : 0n, "put");
      work.set(k, v);
    }
  }
  if (rnd(4) === 0) eq(u(x.clever_db_rollback(...C)), 0n, "abort");
  else {
    eq(u(x.clever_db_prepare(...C, ...W)), 0n, "prepare");
    eq(u(x.clever_db_publish(...C)), 0n, "publish");
    model.clear();
    for (const [k, v] of work) model.set(k, v);
  }
  if (t % 50 === 10) { snap = u(x.clever_db_begin_read(...C)); snapModel = new Map(model); }
  if (t % 50 === 40) {
    compare(scan(snap, "", ""), snapModel, "", "", "snapshot");
    eq(u(x.clever_db_end_read(...C, snap)), 0n, "end read");
    snap = 0n;
  }
  if (t % 10 === 0) {
    for (let i = 0; i < 50; i++) { const k = "key" + String(rnd(3000)).padStart(rnd(2) ? 6 : 1, "0"); eq(get(k), model.get(k), "get"); }
    compare(scan(0n, "key1", "key3"), model, "key1", "key3", "range");
  }
  if (t % 100 === 99 && snap === 0n) eq(u(x.clever_db_check(...C, ...M, marks, PAGES)), BigInt(model.size), "structure");
}
compare(scan(0n, "", ""), model, "", "", "everything");
eq(u(x.clever_db_count(...C, 0n)), BigInt(model.size), "count");
console.log(`wasm: 0 imports, 600 transactions, ${model.size} records, ${checks} comparisons with a JavaScript Map: all equal`);
