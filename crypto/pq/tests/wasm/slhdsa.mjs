// Shared parameter sizes and caller-owned Wasm linear memory for the two SLH-DSA harnesses.
import { readFileSync } from "node:fs";

const shapes = [
  ["128s", 16, 7856], ["128f", 16, 17088],
  ["192s", 24, 16224], ["192f", 24, 35664],
  ["256s", 32, 29792], ["256f", 32, 49856],
];
const sets = ["sha2", "shake"].flatMap((hash, h) => shapes.map(([shape, n, sig], i) => ({
  tag: `${hash}_${shape}`, n, sig, pk: 2 * n, sk: 4 * n, fastId: 6 * h + i + 1,
})));

export function selectedSets(name) {
  if (name === undefined) return sets;
  const tag = name.toLowerCase().replaceAll("-", "_").replace(/^slh_dsa_/, "");
  const set = sets.find(s => s.tag === tag);
  if (!set) throw new Error(`Unknown parameter set '${name}'. Choose from ${sets.map(s => s.tag).join(", ")}`);
  return [set];
}

export async function loadWasm(path, fast = false) {
  // The benchmark only calls seeded/deterministic APIs. Any RNG request is an ABI error.
  const imports = fast ? { fastslhdsa: { random_fill() { throw new Error("Unexpected RNG request"); } } } : {};
  const { instance: { exports: ex } } = await WebAssembly.instantiate(readFileSync(path), imports);
  const base = fast ? ex.fastslhdsa_wasm_heap_base() : ex.__heap_base?.value;
  if (!Number.isInteger(base) || base <= 0 || !(ex.memory instanceof WebAssembly.Memory)) {
    throw new Error(`${path} must export linear memory and its heap base`);
  }
  let top = base;
  function alloc(length) {
    const ptr = Math.ceil(top / 16) * 16;
    top = ptr + Math.max(1, length);
    const need = top - ex.memory.buffer.byteLength;
    if (need > 0) ex.memory.grow(Math.ceil(need / 65536));
    return ptr;
  }
  // memory.grow detaches old views. Obtain a view only at the point of use.
  const view = (ptr, size) => Buffer.from(ex.memory.buffer, ptr, size);
  function put(bytes) {
    const ptr = alloc(bytes.length);
    view(ptr, bytes.length).set(bytes);
    return ptr;
  }
  return { ex, alloc, view, put, reset() { top = base; } };
}

export function cleverExports(ex, tag, operations) {
  return Object.fromEntries(operations.map(op => {
    const symbol = `pq_slhdsa_${tag}_${op}`;
    if (typeof ex[symbol] !== "function") throw new Error(`Missing Wasm export ${symbol}`);
    return [op, ex[symbol]];
  }));
}
