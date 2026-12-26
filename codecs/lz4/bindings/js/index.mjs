// LZ4 blocks and frames, over the clever-lz4 WebAssembly module (no imports).

const DST_TOO_SMALL = 11;
const DEFAULT_MAX_SIZE = 2 ** 28;
const NAMES = {
  2: "bad block size",
  3: "bad block mode",
  4: "bad parameter",
  5: "bad level",
  6: "wrong header version",
  7: "wrong block checksum",
  8: "reserved flag set",
  10: "input too large",
  11: "output too large",
  12: "incomplete frame header",
  13: "not an LZ4 frame",
  14: "wrong frame size",
  16: "decompression failed",
  17: "wrong header checksum",
  18: "wrong content checksum",
};

/** `code` is an LZ4F_errorCodes value. */
export class Lz4Error extends Error {
  constructor(code) {
    super(`lz4: ${NAMES[code] ?? "error"} (${code})`);
    this.name = "Lz4Error";
    this.code = code;
  }
}

async function compile(source) {
  if (source instanceof WebAssembly.Module) return source;
  if (source instanceof URL || typeof source === "string") {
    const url = new URL(source, import.meta.url);
    if (url.protocol === "file:") {
      const { readFile } = await import("node:fs/promises");
      source = await readFile(url);
    } else {
      const response = await fetch(url);
      if (!response.ok) throw new Error(`${url}: ${response.status}`);
      source = await response.arrayBuffer();
    }
  }
  return WebAssembly.compile(source);
}

function bytes(data) {
  if (ArrayBuffer.isView(data)) return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
  if (data instanceof ArrayBuffer) return new Uint8Array(data);
  throw new TypeError("expected a Uint8Array or an ArrayBuffer");
}

/** The module's memory above __heap_base, laid out afresh by every call. */
class Memory {
  constructor(exports) {
    this.memory = exports.memory;
    this.base = Number(exports.__heap_base.value);
  }
  /** Pointers to disjoint regions of the given sizes. Invalidates earlier views. */
  place(sizes, base = this.base) {
    let end = base;
    const at = sizes.map((size) => {
      const p = Math.ceil(end / 64) * 64;
      end = p + size;
      return p;
    });
    const missing = end - this.memory.buffer.byteLength;
    if (missing > 0) this.memory.grow(Math.ceil(missing / 65536));
    return at;
  }
  view(at, size) {
    return new Uint8Array(this.memory.buffer, at, size);
  }
}

/** Loads the library: from dist/lz4.wasm beside this file, or from `source`, a URL, the
 * module's bytes or a compiled WebAssembly.Module (needed where bytes cannot be compiled, as
 * in workers). */
export async function load(source = new URL("./dist/lz4.wasm", import.meta.url)) {
  const instance = await WebAssembly.instantiate(await compile(source), {});
  return new Lz4(instance.exports);
}

function clamp(level) {
  if (!Number.isInteger(level)) throw new RangeError("level must be an integer");
  return Math.max(-(2 ** 31) + 1, Math.min(level, 12));
}

class Lz4 {
  #x;
  #m;
  constructor(exports) {
    this.#x = exports;
    this.#m = new Memory(exports);
  }

  #check(r) {
    if (this.#x.clever_lz4_is_error(r)) throw new Lz4Error(Number(this.#x.clever_lz4_error_code(r)));
    return Number(r);
  }

  /** Runs call(size) with an output size that grows up to maxSize. */
  #grow(first, maxSize, call) {
    if (!(Number.isSafeInteger(maxSize) && maxSize >= 0)) throw new RangeError("bad maxSize");
    for (let size = Math.min(first, maxSize); ; size = Math.min(Math.max(4 * size, 65536), maxSize)) {
      const { r, at } = call(size);
      if (!this.#x.clever_lz4_is_error(r)) return this.#m.view(at, Number(r)).slice();
      const code = Number(this.#x.clever_lz4_error_code(r));
      if (code !== DST_TOO_SMALL || size === maxSize) throw new Lz4Error(code);
    }
  }

  #place(data, ...sizes) {
    const at = this.#m.place([data.length, ...sizes]);
    this.#m.view(at[0], data.length).set(data);
    return at;
  }

  compressBlock(data, { level = 0 } = {}) {
    data = bytes(data);
    level = clamp(level);
    const n = BigInt(data.length);
    const cap = this.#x.clever_lz4_compress_bound(n);
    if (cap === 0n) throw new Lz4Error(10);
    const hc = level >= 3;
    const size = hc ? this.#x.clever_lz4_ws_size_hc() : this.#x.clever_lz4_ws_size_fast();
    const [src, ws, dst] = this.#place(data, Number(size), Number(cap));
    const r = hc
      ? this.#x.clever_lz4_compress_hc_ws(src, n, dst, cap, level, ws, size)
      : this.#x.clever_lz4_compress_fast_ws(src, n, dst, cap, BigInt(1 + Math.max(0, -level)), ws, size);
    return this.#m.view(dst, this.#check(r)).slice();
  }

  decompressBlock(data, maxSize) {
    data = bytes(data);
    if (!(Number.isSafeInteger(maxSize) && maxSize >= 0)) throw new RangeError("bad maxSize");
    const [src, dst] = this.#place(data, maxSize);
    const r = this.#x.clever_lz4_decompress_safe(src, BigInt(data.length), dst, BigInt(maxSize));
    return this.#m.view(dst, this.#check(r)).slice();
  }

  compress(data, { level = 0, blockSizeId = 0, independentBlocks = false, blockChecksum = false,
    checksum = false, storeSize = true } = {}) {
    data = bytes(data);
    level = clamp(level);
    if (![0, 4, 5, 6, 7].includes(blockSizeId)) throw new Lz4Error(2);
    const n = BigInt(data.length);
    const id = BigInt(blockSizeId);
    const opts = BigInt((independentBlocks ? 1 : 0) | (blockChecksum ? 2 : 0) | (checksum ? 4 : 0) | (storeSize ? 8 : 0));
    const cap = this.#check(this.#x.clever_lz4f_compress_bound(n, id, opts));
    const size = this.#check(this.#x.clever_lz4f_ws_size(level));
    const [src, ws, dst] = this.#place(data, size, cap);
    const r = this.#x.clever_lz4f_compress_ws(dst, BigInt(cap), src, n, level, id, opts, ws, BigInt(size));
    return this.#m.view(dst, this.#check(r)).slice();
  }

  decompress(data, { maxSize = DEFAULT_MAX_SIZE } = {}) {
    data = bytes(data);
    const n = BigInt(data.length);
    const [src] = this.#place(data);
    // The declared size is untrusted: a first guess, capped by maxSize.
    const declared = this.#x.clever_lz4f_content_size(src, n);
    const known = declared !== 0n && !this.#x.clever_lz4_is_error(declared);
    const first = known ? Number(BigInt.asUintN(64, declared)) : 4 * data.length;
    return this.#grow(first, maxSize, (cap) => {
      const [, at] = this.#m.place([data.length, cap]);
      return { at, r: this.#x.clever_lz4f_decompress(at, BigInt(cap), src, n) };
    });
  }
}
