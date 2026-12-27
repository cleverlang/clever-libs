// UTF-8 validation and counting, over the clever-utf8 WebAssembly module (no imports).

const NAMES = {
  1: "header bits",
  2: "too short",
  3: "too long",
  4: "overlong",
  5: "too large",
  6: "surrogate",
};

/** The input is not UTF-8: `code` says why, `position` is the byte offset. */
export class Utf8Error extends Error {
  constructor(code, position) {
    super(`invalid UTF-8 at byte ${position}: ${NAMES[code]}`);
    this.name = "Utf8Error";
    this.code = code;
    this.position = position;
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

/** Loads the library: from dist/utf8.wasm beside this file, or from `source`, a URL, the
 * module's bytes or a compiled WebAssembly.Module (needed where bytes cannot be compiled, as
 * in workers). */
export async function load(source = new URL("./dist/utf8.wasm", import.meta.url)) {
  const instance = await WebAssembly.instantiate(await compile(source), {});
  return new Utf8(instance.exports);
}

class Utf8 {
  #x;
  #m;
  constructor(exports) {
    this.#x = exports;
    this.#m = new Memory(exports);
  }

  /** Copies `data` in, and returns its pointer, its length and a pointer to `extra` bytes. */
  #input(data, extra = 0) {
    data = bytes(data);
    const [at, out] = this.#m.place([data.length, extra * data.length]);
    this.#m.view(at, data.length).set(data);
    return [at, BigInt(data.length), out];
  }

  #check(r) {
    if (this.#x.clever_utf8_is_error(r)) {
      throw new Utf8Error(Number(this.#x.clever_utf8_error_code(r)), Number(this.#x.clever_utf8_error_pos(r)));
    }
    return Number(r);
  }

  isValid(data) {
    const [at, n] = this.#input(data);
    return !this.#x.clever_utf8_is_error(this.#x.clever_utf8_validate(at, n));
  }

  validate(data) {
    const [at, n] = this.#input(data);
    this.#check(this.#x.clever_utf8_validate(at, n));
  }

  count(data) {
    const [at, n, out] = this.#input(data, 4);
    return this.#check(this.#x.clever_utf8_to_utf32(out, n, at, n));
  }

  utf16Length(data) {
    const [at, n] = this.#input(data);
    this.#check(this.#x.clever_utf8_validate(at, n));
    return Number(this.#x.clever_utf16_len_from_utf8(at, n));
  }
}
