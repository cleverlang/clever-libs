// The wasm builds against fflate (the library clevertools runs) and the native C build.
//
//   node tests/wasm/check.mjs FFLATE_ESM DATA_DIR NATIVE_ZIP NATIVE_GZ W1.wasm[,W2.wasm...]
//
// For each module: fflate.zipSync archives (levels 0, 1, 6, 9, data descriptors off/on are
// fflate's own choice) are read back byte for byte; Clever's archives at levels 0..12 are
// read by fflate.unzipSync; gzip both ways (fflate.gzipSync -> clever_gunzip, clever gzip ->
// fflate.gunzipSync, multi-member); the archive and gzip member of the native build
// (zipcli, same inputs, level and date) come out byte for byte the same; damaged archives
// are rejected. Exit 1 on the first failure.
import { readFileSync } from "node:fs";

const [FF, DATA, NATIVE_ZIP, NATIVE_GZ, mods] = process.argv.slice(2);
const fflate = await import(FF);
const enc = new TextEncoder(), dec = new TextDecoder();
let checks = 0;
const fail = (m) => { console.log("FAIL: " + m); process.exit(1); };
const eq = (a, b) => a.length === b.length && Buffer.compare(Buffer.from(a), Buffer.from(b)) === 0;

function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  if (WebAssembly.Module.imports(mod).length) fail(`${path}: imports`);
  const ex = new WebAssembly.Instance(mod, {}).exports;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  let top = base;
  const alloc = (n) => { const at = top; top = Math.ceil((top + Number(n) + 16) / 16) * 16; const need = Math.ceil(top / 65536) - ex.memory.buffer.byteLength / 65536; if (need > 0) ex.memory.grow(need); return at; };
  const put = (b) => { const at = alloc(b.length); new Uint8Array(ex.memory.buffer, at, b.length).set(b); return at; };
  const get = (at, n) => new Uint8Array(ex.memory.buffer, at, Number(n)).slice();
  return { ex, alloc, put, get, reset: () => { top = base; } };
}

function zip(M, files, level, dos) {
  const { ex } = M; M.reset();
  const names = Object.keys(files).map((n) => enc.encode(n)), datas = Object.values(files);
  let total = Number(ex.clever_zip_end_bound(0n));
  for (let i = 0; i < datas.length; i++) total += Number(ex.clever_zip_entry_bound(BigInt(datas[i].length), BigInt(names[i].length)) + ex.clever_zip_central_bound(BigInt(names[i].length)));
  const wsn = ex.clever_zip_deflate_ws_size(), ws = M.alloc(wsn), infos = M.alloc(128 * datas.length);
  const np = names.map((n) => M.put(n)), dp = datas.map((d) => M.put(d)), dst = M.alloc(total);
  let off = 0;
  for (let i = 0; i < datas.length; i++) {
    const r = ex.clever_zip_write_entry(dst + off, BigInt(total - off), dp[i], BigInt(datas[i].length), np[i], BigInt(names[i].length), level, dos, BigInt(off), 0, infos + 128 * i, 128n, ws, wsn);
    if (ex.clever_zip_is_error(r)) fail(`write_entry level ${level}: ${ex.clever_zip_error_code(r)}`);
    off += Number(r);
  }
  const cd = off;
  for (let i = 0; i < datas.length; i++) off += Number(ex.clever_zip_write_central(dst + off, BigInt(total - off), np[i], BigInt(names[i].length), infos + 128 * i, 128n));
  const r = ex.clever_zip_write_end(dst + off, BigInt(total - off), BigInt(datas.length), BigInt(cd), BigInt(off - cd), 0, 0n);
  if (ex.clever_zip_is_error(r)) fail("write_end");
  return M.get(dst, off + Number(r));
}

// name -> bytes, or the error code
function unzip(M, z) {
  const { ex } = M; M.reset();
  const s = M.put(z), st = M.alloc(64), info = M.alloc(128), ws = M.alloc(ex.clever_zip_inflate_ws_size());
  const count = ex.clever_zip_open(s, BigInt(z.length), st, 64n);
  if (ex.clever_zip_is_error(count)) return Number(ex.clever_zip_error_code(count));
  let pos = ex.clever_zip_first(st, 64n);
  const out = {};
  for (let i = 0n; i < count; i++) {
    const r = ex.clever_zip_next(s, BigInt(z.length), st, 64n, pos, 0, info, 128n);
    if (ex.clever_zip_is_error(r)) return Number(ex.clever_zip_error_code(r));
    pos = r;
    const iv = new BigUint64Array(ex.memory.buffer, info, 16);
    const us = Number(iv[7]), name = dec.decode(new Uint8Array(ex.memory.buffer, s + Number(iv[1]), Number(iv[2])));
    const d = M.alloc(us + 1);
    const e = ex.clever_zip_extract(d, BigInt(us), s, BigInt(z.length), info, 128n, ws, ex.clever_zip_inflate_ws_size());
    if (ex.clever_zip_is_error(e)) return Number(ex.clever_zip_error_code(e));
    out[name] = M.get(d, us);
  }
  return out;
}

function gzip(M, src, level, name = "") {
  const { ex } = M; M.reset();
  const nb = enc.encode(name), cap = Number(ex.clever_gzip_bound(BigInt(src.length), BigInt(nb.length), 0n));
  const s = M.put(src), n = M.put(nb), wsn = ex.clever_zip_deflate_ws_size(), ws = M.alloc(wsn), d = M.alloc(cap);
  const r = ex.clever_gzip_compress(d, BigInt(cap), s, BigInt(src.length), level, 1700000000, n, BigInt(nb.length), 0, 0n, 3 << 8, ws, wsn);
  if (ex.clever_zip_is_error(r)) fail("gzip " + ex.clever_zip_error_code(r));
  return M.get(d, Number(r));
}

function gunzip(M, gz, cap) {
  const { ex } = M; M.reset();
  const s = M.put(gz), wsn = ex.clever_zip_inflate_ws_size(), ws = M.alloc(wsn), d = M.alloc(cap);
  const r = ex.clever_gunzip(d, BigInt(cap), s, BigInt(gz.length), ws, wsn);
  if (ex.clever_zip_is_error(r)) return Number(ex.clever_zip_error_code(r));
  return M.get(d, Number(r));
}

const sameFiles = (got, want, what) => {
  if (typeof got === "number") fail(`${what}: error ${got}`);
  const a = Object.keys(got).sort(), b = Object.keys(want).sort();
  if (a.join("|") !== b.join("|")) fail(`${what}: names ${a} vs ${b}`);
  for (const k of b) if (!eq(got[k], want[k])) fail(`${what}: ${k} differs`);
  checks++;
};

const rd = (f) => new Uint8Array(readFileSync(`${DATA}/${f}`));
const text = rd("text-c.txt"), json = rd("data.json").subarray(0, 400000), jpg = rd("photo-1080p.jpg");
const files = { "src/text-c.txt": text, "data.json": json, "img/photo.jpg": jpg, "empty": new Uint8Array(0), "ünï/日本.txt": enc.encode("héllo\n".repeat(500)), "dir/": new Uint8Array(0) };
const nativeFiles = { "text-c.txt": text, "photo.jpg": jpg };

for (const path of mods.split(",")) {
  const M = load(path), { ex } = M;
  const tag = path.split("/").pop();
  const DOS = ex.clever_zip_dos_pack(2024, 5, 17, 13, 45, 30);
  for (const level of [0, 1, 6, 9]) {
    const fz = fflate.zipSync(Object.fromEntries(Object.entries(files).map(([k, v]) => [k, [v, { level }]])));
    sameFiles(unzip(M, fz), files, `${tag}: fflate L${level} -> Clever`);
  }
  for (let level = 0; level <= 12; level++) {
    const z = zip(M, files, level, DOS);
    sameFiles(fflate.unzipSync(z), files, `${tag}: Clever L${level} -> fflate`);
    sameFiles(unzip(M, z), files, `${tag}: Clever L${level} -> Clever`);
  }
  // the native build's archive and gzip member, byte for byte
  if (!eq(zip(M, nativeFiles, 6, DOS), readFileSync(NATIVE_ZIP))) fail(`${tag}: archive differs from the native build's`);
  if (!eq(gzip(M, text, 6, "text-c.txt"), readFileSync(NATIVE_GZ))) fail(`${tag}: gzip member differs from the native build's`);
  checks += 2;
  // gzip both ways, multi-member
  for (const level of [1, 6, 9]) {
    const g = gzip(M, json, level, "data.json");
    if (!eq(fflate.gunzipSync(g), json)) fail(`${tag}: fflate gunzip of Clever L${level}`);
    const f = fflate.gzipSync(json, { level });
    const back = gunzip(M, f, json.length + 64);
    if (typeof back === "number" || !eq(back, json)) fail(`${tag}: Clever gunzip of fflate L${level}`);
    checks += 2;
  }
  const mm = new Uint8Array([...fflate.gzipSync(text.subarray(0, 5000)), ...gzip(M, jpg, 6), ...fflate.gzipSync(new Uint8Array(0))]);
  const back = gunzip(M, mm, 5000 + jpg.length + 64);
  if (typeof back === "number" || !eq(back, new Uint8Array([...text.subarray(0, 5000), ...jpg]))) fail(`${tag}: multi-member`);
  if (gunzip(M, mm, 5000 + jpg.length - 1) !== 1) fail(`${tag}: multi-member one byte short not rejected`);
  checks += 2;
  // rejections: a byte after the end record (40), a path that escapes (48), a flipped data byte (CRC 46 or a DEFLATE error)
  const good = zip(M, { "a.txt": text }, 6, DOS);
  if (unzip(M, new Uint8Array([...good, 0])) !== 40) fail(`${tag}: trailing byte`);
  const evil = fflate.zipSync({ "../evil.txt": enc.encode("x") });
  if (unzip(M, evil) !== 48) fail(`${tag}: ../ accepted`);
  const flip = good.slice(); flip[200] ^= 0x10;
  if (typeof unzip(M, flip) !== "number") fail(`${tag}: damaged data accepted`);
  checks += 3;
}
console.log(`   wasm: ${checks} checks against fflate and the native build (${mods.split(",").length} modules)`);
