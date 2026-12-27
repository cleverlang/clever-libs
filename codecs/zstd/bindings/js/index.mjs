// Zstandard frames, over the clever-zstd WebAssembly module (no imports).

const DST_TOO_SMALL = 70;
const DEFAULT_MAX_SIZE = 2 ** 28;
const NAMES = {
  10: "not a zstd frame",
  14: "unsupported frame parameter",
  16: "window too large",
  20: "corrupted data",
  22: "wrong checksum",
  24: "bad literals header",
  30: "corrupted dictionary",
  32: "wrong dictionary",
  42: "parameter out of bound",
  44: "table log too large",
  66: "workspace too small",
  70: "output too large",
  72: "truncated or wrong source size",
};

/** `code` is a ZSTD_ErrorCode. */
export class ZstdError extends Error {
  constructor(code) {
    super(`zstd: ${NAMES[code] ?? "error"} (${code})`);
    this.name = "ZstdError";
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

/** Loads the library: from dist/zstd.wasm beside this file, or from `source`, a URL, the
 * module's bytes or a compiled WebAssembly.Module (needed where bytes cannot be compiled, as
 * in workers). */
export async function load(source = new URL("./dist/zstd.wasm", import.meta.url)) {
  const instance = await WebAssembly.instantiate(await compile(source), {});
  return new Zstd(instance.exports);
}

class Zstd {
  #x;
  #m;
  constructor(exports) {
    this.#x = exports;
    this.#m = new Memory(exports);
  }

  #check(r) {
    if (this.#x.clever_zstd_is_error(r)) throw new ZstdError(Number(this.#x.clever_zstd_error_code(r)));
    return Number(r);
  }

  /** Runs call(size) with an output size that grows up to maxSize. */
  #grow(first, maxSize, call) {
    if (!(Number.isSafeInteger(maxSize) && maxSize >= 0)) throw new RangeError("bad maxSize");
    for (let size = Math.min(first, maxSize); ; size = Math.min(Math.max(4 * size, 65536), maxSize)) {
      const { r, at } = call(size);
      if (!this.#x.clever_zstd_is_error(r)) return this.#m.view(at, Number(r)).slice();
      const code = Number(this.#x.clever_zstd_error_code(r));
      if (code !== DST_TOO_SMALL || size === maxSize) throw new ZstdError(code);
    }
  }

  compress(data, { level = 3, checksum = false } = {}) {
    data = bytes(data);
    if (!(Number.isInteger(level) && level >= 0 && level <= 19)) {
      throw new RangeError("level must be 1 to 19 (0: the default, 3)");
    }
    const n = BigInt(data.length);
    const cap = this.#check(this.#x.clever_zstd_compress_bound(n));
    const size = this.#check(this.#x.clever_zstd_cctx_size(level, n));
    const [src, ws, dst] = this.#m.place([data.length, size, cap]);
    this.#m.view(src, data.length).set(data);
    const r = this.#x.clever_zstd_compress_ws(dst, BigInt(cap), src, n, level, checksum ? 1 : 0, ws, BigInt(size));
    return this.#m.view(dst, this.#check(r)).slice();
  }

  contentSize(data) {
    data = bytes(data);
    const [src] = this.#m.place([data.length]);
    this.#m.view(src, data.length).set(data);
    const n = BigInt.asUintN(64, this.#x.clever_zstd_get_frame_content_size(src, BigInt(data.length)));
    if (n === 2n ** 64n - 2n) throw new ZstdError(10);
    return n === 2n ** 64n - 1n ? null : Number(n);
  }

  decompress(data, { maxSize = DEFAULT_MAX_SIZE } = {}) {
    data = bytes(data);
    const size = Number(this.#x.clever_zstd_dctx_size());
    const [src, ws] = this.#m.place([data.length, size]);
    this.#m.view(src, data.length).set(data);
    const n = BigInt(data.length);
    // The declared size is untrusted: a first guess, capped by maxSize.
    const declared = BigInt.asUintN(64, this.#x.clever_zstd_get_frame_content_size(src, n));
    const first = declared < 2n ** 64n - 2n ? Number(declared) : 4 * data.length;
    return this.#grow(first, maxSize, (cap) => {
      const [, , at] = this.#m.place([data.length, size, cap]);
      return { at, r: this.#x.clever_zstd_decompress_ws(at, BigInt(cap), src, n, ws, BigInt(size)) };
    });
  }
}
