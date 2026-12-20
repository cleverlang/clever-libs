// clever-json compiled to WebAssembly, on a batch (tests/c/cj.c's format): per document the
// parse in canonical form (as `cj canon`), so tests/difftest.py compares it with the model.
// With MODE `all`, each line is the canon, then `|` and the validate verdict, then `|` and
// the written text in hex (as `cj validate`, `cj roundtrip`).
//
//   node --no-maglev tests/wasm/run.mjs MODULE.wasm BATCH [canon|all]
//
// Buffers live in the module's memory above __heap_base, sized by the *_size exports; the
// module imports nothing (an import would be a host call, which @noabort(strict) excludes).
import { readFileSync } from "node:fs";

const [path, batchPath, mode = "canon"] = process.argv.slice(2);
const mod = new WebAssembly.Module(readFileSync(path));
if (WebAssembly.Module.imports(mod).length) {
  console.error(`${path}: imports ${WebAssembly.Module.imports(mod).map((i) => i.name).join(", ")}`);
  process.exit(2);
}
const ex = new WebAssembly.Instance(mod, {}).exports;
const mem = ex.memory;
const B = (x) => BigInt(x);
const N = (x) => Number(x);
const isErr = (r) => ex.clever_json_is_error(r) !== 0;
const code = (r) => N(ex.clever_json_error_code(r));

const batch = readFileSync(batchPath);
const hex = (u8) => Buffer.from(u8).toString("hex");

function layout(n) {
  const align = (x) => Math.ceil(x / 64) * 64;
  const pad = N(ex.clever_json_padding());
  const idxN = N(ex.clever_json_idx_size(B(n))), tapeN = N(ex.clever_json_tape_size(B(n)));
  const strsN = N(ex.clever_json_strs_size(B(n))), stackN = N(ex.clever_json_stack_size());
  const outN = N(ex.clever_json_write_size(B(n)));
  const l = {};
  l.doc = align(N(ex.__heap_base.value));
  l.idx = align(l.doc + n + pad);
  l.tape = align(l.idx + 4 * idxN);
  l.strs = align(l.tape + 8 * tapeN);
  l.stack = align(l.strs + strsN);
  l.out = align(l.stack + 8 * stackN);
  l.end = l.out + outN;
  Object.assign(l, { n, pad, idxN, tapeN, strsN, stackN, outN });
  const need = Math.ceil(l.end / 65536) - mem.buffer.byteLength / 65536;
  if (need > 0) mem.grow(need);
  return l;
}

function canon(l, words) {
  const tape = new BigUint64Array(mem.buffer, l.tape, l.tapeN);
  const strs = new Uint8Array(mem.buffer, l.strs, l.strsN);
  const out = ["OK"];
  const str = (w) => {
    const at = N(w & 0xFFFFFFFFFFFFFFn);
    const len = strs[at] | (strs[at + 1] << 8) | (strs[at + 2] << 16) | (strs[at + 3] * 16777216);
    return hex(strs.subarray(at + 4, at + 4 + len));
  };
  // the tape in order; a container's open word knows its count
  const stack = [];
  for (let t = 1; t < words - 1; ) {
    const w = tape[t];
    const k = String.fromCharCode(N(w >> 56n));
    const inObj = stack.length && stack[stack.length - 1].obj;
    const keyNext = inObj && stack[stack.length - 1].n % 2 === 0;
    if (k !== "}" && k !== "]" && stack.length) stack[stack.length - 1].n++;
    if (k === "{" || k === "[") {
      out.push(k + N((w >> 32n) & 0xFFFFFFn));
      stack.push({ obj: k === "{", n: 0 });
      t++;
    } else if (k === "}" || k === "]") {
      out.push(k);
      stack.pop();
      t++;
    } else if (k === '"') {
      out.push((keyNext ? "k" : "s") + str(w));
      t++;
    } else if (k === "l") {
      out.push("i" + BigInt.asIntN(64, tape[t + 1]).toString());
      t += 2;
    } else if (k === "u") {
      out.push("i" + tape[t + 1].toString());
      t += 2;
    } else if (k === "d") {
      out.push("d" + tape[t + 1].toString(16).padStart(16, "0"));
      t += 2;
    } else {
      out.push(k);
      t++;
    }
  }
  return out.join(" ");
}

const lines = [];
let at = 0;
while (at + 4 <= batch.length) {
  const n = batch.readUInt32LE(at);
  at += 4;
  const doc = batch.subarray(at, at + n);
  at += n;
  const l = layout(n);
  const m8 = new Uint8Array(mem.buffer);
  m8.set(doc, l.doc);
  for (let k = 0; k < l.pad; k++) m8[l.doc + n + k] = 0xa5 ^ ((k * 37) & 255);
  const r = ex.clever_json_parse(l.doc, B(n + l.pad), B(n), l.idx, B(l.idxN), l.tape, B(l.tapeN),
    l.strs, B(l.strsN), l.stack, B(l.stackN));
  let line = isErr(r) ? `ERR ${code(r)}` : canon(l, N(r));
  if (mode === "all") {
    const v = ex.clever_json_validate(l.doc, B(n), l.idx, B(l.idxN), l.stack, B(l.stackN));
    line += "|" + (v === 0n ? "OK" : `ERR ${N(v)}`);
    if (!isErr(r)) {
      const w = ex.clever_json_write(l.tape, B(l.tapeN), r, l.strs, B(l.strsN), l.out, B(l.outN), l.stack, B(l.stackN));
      line += "|" + (isErr(w) ? `ERR ${code(w)}` : "OK " + hex(new Uint8Array(mem.buffer, l.out, N(w))));
    }
  }
  lines.push(line);
}
process.stdout.write(lines.join("\n") + (lines.length ? "\n" : ""));
