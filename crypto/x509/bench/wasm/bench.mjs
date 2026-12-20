// clever-x509 in WebAssembly: x509_parse of the leaf and x509_verify of the 3-certificate
// path (tests/certs), per module given (`clever wasm --direct` and the LLVM route), in
// node. ROUNDS rounds of about MS ms per (operation, algorithm, module), interleaved;
// the median, min and max ns per operation.
//   node bench/wasm/bench.mjs DIRECT.wasm LLVM.wasm CERTDIR [ROUNDS] [MS]
import { readFileSync } from "node:fs";
import { basename } from "node:path";

const [direct, llvm, dir, roundsArg, msArg] = process.argv.slice(2);
const rounds = Number(roundsArg ?? 15), ms = Number(msArg ?? 150);
const algs = ["ed25519", "p256", "rsa2048"];
const host = Buffer.from("www.example.com"), NOW = 1767225600n;

function load(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`import ${imp.name} called`); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const base = Math.ceil(Number(ex.__heap_base.value) / 16) * 16;
  const at = { work: base, info: base + 65536, pend: base + 65536 + 256, host: base + 65536 + 1024, bufs: base + 65536 + 2048 };
  const need = Math.ceil((at.bufs + 3 * 3 * 8192) / 65536) - ex.memory.buffer.byteLength / 65536;
  if (need > 0) ex.memory.grow(need);
  const u8 = new Uint8Array(ex.memory.buffer);
  u8.set(host, at.host);
  const fx = algs.map((a, k) => {
    const f = {};
    let p = at.bufs + k * 3 * 8192;
    for (const w of ["leaf", "chain", "root"]) {
      const b = readFileSync(`${dir}/${a}-${w}.der`);
      u8.set(b, p); f[w] = [p, BigInt(b.length)]; p += 8192;
    }
    return f;
  });
  const ops = [
    (f) => ex.x509_parse(f.leaf[0], f.leaf[1], at.info, 256n, at.work),
    (f) => ex.x509_verify(f.chain[0], f.chain[1], f.root[0], f.root[1], at.host, 15n, NOW, 0n, at.pend, 512n, at.work),
  ];
  return { name: basename(path), fx, ops };
}

const mods = [load(direct), load(llvm)];
for (const m of mods) for (const f of m.fx) for (const op of m.ops) if (op(f) !== 0n) throw new Error(`${m.name}: fixture fails`);
const res = {};
for (let r = 0; r < rounds; r++)
  for (let o = 0; o < 2; o++) for (let a = 0; a < 3; a++) for (const m of mods) {
    const f = m.fx[a], op = m.ops[o];
    let batch = 1, t;
    for (;;) { const t0 = performance.now(); for (let k = 0; k < batch; k++) op(f); t = performance.now() - t0; if (t > ms / 8) break; batch *= 2; }
    const n = Math.max(1, Math.round(batch * ms / t));
    const t0 = performance.now();
    for (let k = 0; k < n; k++) op(f);
    const key = `${["parse", "verify"][o]} ${algs[a]} ${m.name}`;
    (res[key] ??= []).push(((performance.now() - t0) * 1e6) / n);
  }
for (const [k, v] of Object.entries(res)) {
  v.sort((x, y) => x - y);
  const [op, alg, name] = k.split(" ");
  console.log(`${op.padEnd(7)} ${alg.padEnd(8)} ${name.padEnd(22)} median ${v[v.length >> 1].toFixed(1).padStart(10)} ns  min ${v[0].toFixed(1).padStart(10)}  max ${v[v.length - 1].toFixed(1).padStart(10)}  (${v.length} rounds)`);
}
