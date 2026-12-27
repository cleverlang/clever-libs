// JSON validation, parsing, minification and queries, over the clever-json WebAssembly module
// (no imports). Under Node 24 run it with --no-maglev: Maglev hangs at exit on this module.

const TOO_LARGE = 2;
const NOT_FOUND = 15;
const NAMES = {
  1: "buffer too small",
  2: "input too large",
  3: "not UTF-8",
  4: "control character in a string",
  5: "bad escape",
  6: "lone surrogate",
  7: "unclosed string",
  8: "syntax error",
  9: "malformed number",
  10: "number out of range",
  11: "malformed literal",
  12: "nested too deeply",
  13: "malformed JSON Pointer",
  14: "corrupted tape",
  15: "not found",
};

/** `code` is one of the codes of the clever-json README. */
export class JsonError extends Error {
  constructor(code) {
    super(`json: ${NAMES[code] ?? "error"} (${code})`);
    this.name = "JsonError";
    this.code = code;
  }
}

const encoder = new TextEncoder();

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

/** Loads the library: from dist/json.wasm beside this file, or from `source`, a URL, the
 * module's bytes or a compiled WebAssembly.Module (needed where bytes cannot be compiled, as
 * in workers). */
export async function load(source = new URL("./dist/json.wasm", import.meta.url)) {
  const instance = await WebAssembly.instantiate(await compile(source), {});
  return new Json(instance.exports);
}

const decoder = new TextDecoder("utf-8", { ignoreBOM: true });

function input(data) {
  if (typeof data !== "string") return bytes(data);
  if (!data.isWellFormed()) throw new JsonError(6);
  return encoder.encode(data);
}

class Json {
  #x;
  #m;
  #resident = null; // the document whose tape and strings are in memory
  constructor(exports) {
    this.#x = exports;
    this.#m = new Memory(exports);
  }

  #check(r) {
    if (this.#x.clever_json_is_error(r)) throw new JsonError(Number(this.#x.clever_json_error_code(r)));
    return Number(r);
  }

  #length(data) {
    const n = BigInt(data.length);
    if (n > this.#x.clever_json_max_len()) throw new JsonError(TOO_LARGE);
    this.#resident = null;
    return n;
  }

  #validity(data) {
    data = input(data);
    const n = this.#length(data);
    const words = this.#x.clever_json_idx_size(n);
    const depth = this.#x.clever_json_stack_size();
    const [src, idx, stack] = this.#m.place([data.length, 4 * Number(words), 8 * Number(depth)]);
    this.#m.view(src, data.length).set(data);
    return Number(this.#x.clever_json_validate(src, n, idx, words, stack, depth));
  }

  isValid(data) {
    try {
      return this.#validity(data) === 0;
    } catch (e) {
      if (e instanceof JsonError) return false;
      throw e;
    }
  }

  validate(data) {
    const code = this.#validity(data);
    if (code !== 0) throw new JsonError(code);
  }

  minify(data) {
    data = input(data);
    const n = this.#length(data);
    const cap = this.#x.clever_json_minify_size(n);
    const [src, out] = this.#m.place([data.length, Number(cap)]);
    this.#m.view(src, data.length).set(data);
    return this.#m.view(out, this.#check(this.#x.clever_json_minify(src, n, out, cap))).slice();
  }

  parse(data) {
    data = input(data);
    const x = this.#x;
    const n = this.#length(data);
    const padded = n + x.clever_json_padding();
    const [ni, nt, ns, nk] = [x.clever_json_idx_size(n), x.clever_json_tape_size(n),
      x.clever_json_strs_size(n), x.clever_json_stack_size()];
    const [tape, strs, buf, idx, stack] = this.#m.place(
      [8 * Number(nt), Number(ns), Number(padded), 4 * Number(ni), 8 * Number(nk)]);
    this.#m.view(buf, data.length).set(data);
    const words = this.#check(x.clever_json_parse(buf, padded, n, idx, ni, tape, nt, strs, ns, stack, nk));
    return new Document(this.#m.view(tape, 8 * words).slice().buffer, this.#m.view(strs, Number(ns)).slice(), {
      find: (doc, at, key) => this.#query(doc, key, (t, w, s, ns, k, kn) =>
        x.clever_json_find(t, w, w, s, ns, BigInt(at), k, kn)),
      index: (doc, at, i) => this.#query(doc, "", (t, w) => x.clever_json_index(t, w, w, BigInt(at), BigInt(i))),
      pointer: (doc, p) => this.#query(doc, p, (t, w, s, ns, k, kn, scratch) =>
        x.clever_json_pointer(t, w, w, s, ns, k, kn, scratch, kn)),
      write: (doc) => {
        const cap = x.clever_json_write_size(n);
        const [t, s, out, stack] = this.#enter(doc, Number(cap), 8 * Number(nk));
        const w = BigInt(doc.words);
        const r = x.clever_json_write(t, w, w, s, ns, out, cap, stack, nk);
        return this.#m.view(out, this.#check(r)).slice();
      },
    });
  }

  /** Puts the document in memory, unless it still is, with regions of `sizes` above it. */
  #enter(doc, ...sizes) {
    const at = this.#m.place([doc.tape.byteLength, doc.strs.length, ...sizes]);
    if (this.#resident !== doc) {
      this.#m.view(at[0], doc.tape.byteLength).set(new Uint8Array(doc.tape));
      this.#m.view(at[1], doc.strs.length).set(doc.strs);
      this.#resident = doc;
    }
    return at;
  }

  /** The tape index `call` finds, or 0. */
  #query(doc, text, call) {
    const key = encoder.encode(text);
    const [t, s, k, scratch] = this.#enter(doc, key.length, key.length);
    this.#m.view(k, key.length).set(key);
    const r = call(t, BigInt(doc.words), s, BigInt(doc.strs.length), k, BigInt(key.length), scratch);
    if (this.#x.clever_json_is_error(r) && Number(this.#x.clever_json_error_code(r)) === NOT_FOUND) return 0;
    return this.#check(r);
  }
}

const [OBJECT, ARRAY, STRING, INT, UINT, DOUBLE, TRUE, FALSE] = Array.from('{["ludtf', (c) => c.charCodeAt(0));

/** The tape, copied out of the module's memory (docs/DESIGN.md has its format). */
class Tape {
  constructor(tape, strs, queries) {
    Object.assign(this, { tape, strs, queries, words: tape.byteLength / 8 });
    this.u32 = new Uint32Array(tape);
    this.i64 = new BigInt64Array(tape);
    this.f64 = new Float64Array(tape);
  }
  tag(at) {
    return this.u32[2 * at + 1] >>> 24;
  }
  after(at) {
    const tag = this.tag(at);
    if (tag === OBJECT || tag === ARRAY) return this.u32[2 * at];
    return tag === INT || tag === UINT || tag === DOUBLE ? at + 2 : at + 1;
  }
  string(at) {
    const i = this.u32[2 * at] + (this.u32[2 * at + 1] & 0xffffff) * 2 ** 32;
    const s = this.strs;
    const n = (s[i] | (s[i + 1] << 8) | (s[i + 2] << 16) | (s[i + 3] << 24)) >>> 0;
    return decoder.decode(s.subarray(i + 4, i + 4 + n));
  }
}

export class Document {
  #doc;
  constructor(tape, strs, queries) {
    this.#doc = new Tape(tape, strs, queries);
  }
  get root() {
    return new Value(this.#doc, 1);
  }
  pointer(pointer) {
    const at = this.#doc.queries.pointer(this.#doc, pointer);
    return at ? new Value(this.#doc, at) : undefined;
  }
  toJSONBytes() {
    return this.#doc.queries.write(this.#doc);
  }
}

export class Value {
  #doc;
  #at;
  constructor(doc, at) {
    this.#doc = doc;
    this.#at = at;
  }

  get kind() {
    switch (this.#doc.tag(this.#at)) {
      case OBJECT: return "object";
      case ARRAY: return "array";
      case STRING: return "string";
      case INT: case UINT: case DOUBLE: return "number";
      case TRUE: case FALSE: return "boolean";
      default: return "null";
    }
  }

  get(key) {
    if (this.kind !== "object") return undefined;
    const at = this.#doc.queries.find(this.#doc, this.#at, key);
    return at ? new Value(this.#doc, at) : undefined;
  }

  at(i) {
    if (this.kind !== "array" || !Number.isSafeInteger(i) || i < 0) return undefined;
    const at = this.#doc.queries.index(this.#doc, this.#at, i);
    return at ? new Value(this.#doc, at) : undefined;
  }

  *elements() {
    if (this.kind !== "array") return;
    const end = this.#doc.after(this.#at) - 1;
    for (let at = this.#at + 1; at < end; at = this.#doc.after(at)) yield new Value(this.#doc, at);
  }

  *members() {
    if (this.kind !== "object") return;
    const end = this.#doc.after(this.#at) - 1;
    for (let at = this.#at + 1; at < end; at = this.#doc.after(at + 1)) {
      yield [this.#doc.string(at), new Value(this.#doc, at + 1)];
    }
  }

  toJS() {
    const doc = this.#doc;
    const read = (at) => {
      switch (doc.tag(at)) {
        case OBJECT: {
          const object = {};
          const end = doc.after(at) - 1;
          for (let i = at + 1; i < end; i = doc.after(i + 1)) {
            const key = doc.string(i);
            const value = read(i + 1);
            if (key !== "__proto__") object[key] = value;
            else Object.defineProperty(object, key, { value, writable: true, enumerable: true, configurable: true });
          }
          return object;
        }
        case ARRAY: {
          const array = [];
          const end = doc.after(at) - 1;
          for (let i = at + 1; i < end; i = doc.after(i)) array.push(read(i));
          return array;
        }
        case STRING: return doc.string(at);
        case INT: {
          const n = doc.i64[at + 1];
          return Number.isSafeInteger(Number(n)) ? Number(n) : n;
        }
        case UINT: return BigInt.asUintN(64, doc.i64[at + 1]);
        case DOUBLE: return doc.f64[at + 1];
        case TRUE: return true;
        case FALSE: return false;
        default: return null;
      }
    };
    return read(this.#at);
  }
}
