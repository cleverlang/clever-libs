// The Wasm module in JavaScript: a parser and a writer over clever_csv.simd.wasm (or
// clever_csv.wasm, where there is no SIMD) of tools/dist.sh. The module imports nothing and never
// grows or traps; this file gives it memory.
//
//     const csv = await CleverCsv.load(bytesOfTheModule)
//     const t = csv.parse('a,"b ""c"""\r\n')      // { records: 1, width: 2, get(row, column) }
//     t.get(0, 1)                                 // 'b "c"'

export const LENIENT = 1, FLEXIBLE = 2, SKIP_BLANK = 4, SKIP_BOM = 8, UTF8 = 16;
export const LF = 1, QUOTE_ALL = 2, FORMULA_REJECT = 4, FORMULA_PREFIX = 8;
export const ERRORS = ["ok", "room", "argument", "unterminated quote", "unexpected quote",
  "invalid byte after a quote", "inconsistent width", "invalid UTF-8", "field too long",
  "too many columns", "too many records", "input too large"];
const ESCAPED = 0x80000000;
const NONE = 0xFFFFFFFFFFFFFFFFn;

export class CsvError extends Error {
  constructor(code, offset, row, column) {
    super(`${ERRORS[code]} at byte ${offset} (record ${row}, field ${column})`);
    Object.assign(this, { code, offset, row, column });
  }
}

// The engine takes a delimiter as a byte; what is not one must not get that far.
function checkDelimiter(d) {
  if (!Number.isInteger(d) || d < 0 || d > 127 || d === 34 || d === 10 || d === 13) throw new CsvError(2, 0, 0, 0);
}

export class CleverCsv {
  static async load(bytes) {
    return new CleverCsv((await WebAssembly.instantiate(bytes, {})).instance.exports);
  }

  constructor(exports) {
    this.x = exports;
    this.base = (exports.__heap_base.value + 63) & ~63;
  }

  // Places blocks of the given sizes one after the other; their addresses.
  place(...sizes) {
    let at = this.base;
    const out = sizes.map((n) => { const p = at; at = (at + n + 64) & ~63; return p; });
    const short = at - this.x.memory.buffer.byteLength;
    if (short > 0) this.x.memory.grow(Math.ceil(short / 65536));
    return out;
  }

  // Every check of `parse`, without a table; the number of records. Throws a CsvError.
  validate(text, delimiter = 44, flags = SKIP_BOM) {
    checkDelimiter(delimiter);
    const input = typeof text === "string" ? new TextEncoder().encode(text) : text;
    const [inp, info] = this.place(input.length, 64);
    new Uint8Array(this.x.memory.buffer).set(input, inp);
    const code = this.x.clever_csv_validate(inp, BigInt(input.length), delimiter, flags, 8, 0n, info, 8n);
    const w = Array.from(new BigUint64Array(this.x.memory.buffer, info, 8), Number);
    if (code !== 0) throw new CsvError(code, w[4], w[5], w[6]);
    return w[1];
  }

  // The tape of `input` (a Uint8Array): what csvIndex writes, copied out of the module.
  index(input, delimiter = 44, flags = SKIP_BOM) {
    checkDelimiter(delimiter);
    const n = input.length;
    const room = Number(this.x.clever_csv_index_size(BigInt(n)));
    const [inp, ends, firsts, info] = this.place(n, 4 * room, 4 * room, 64);
    new Uint8Array(this.x.memory.buffer).set(input, inp);
    const code = this.x.clever_csv_index(inp, BigInt(n), delimiter, flags, 8, 0n, ends, BigInt(room),
      firsts, BigInt(room), info, 8n);
    const w = Array.from(new BigUint64Array(this.x.memory.buffer, info, 8), Number);
    if (code !== 0) throw new CsvError(code, w[4], w[5], w[6]);
    const copy = (p, k) => new Uint32Array(this.x.memory.buffer, p, k).slice();
    return { ends: copy(ends, w[0]), firsts: flags & FLEXIBLE ? copy(firsts, w[1]) : null,
      records: w[1], width: w[2], from: w[3] };
  }

  parse(text, delimiter = 44, flags = SKIP_BOM) {
    const input = typeof text === "string" ? new TextEncoder().encode(text) : text;
    return new Table(this, input, flags, this.index(input, delimiter, flags));
  }

  // The contents of a field that has quotes in it, given with the quotes around it.
  unescape(raw) {
    const [inp, out] = this.place(raw.length, raw.length);
    new Uint8Array(this.x.memory.buffer).set(raw, inp);
    const n = this.x.clever_csv_unescape_field(inp, BigInt(raw.length), out, BigInt(raw.length));
    return new Uint8Array(this.x.memory.buffer, out, Number(n)).slice();
  }

  // One field as CSV; `only`: it is the only one of its record.
  field(bytes, { delimiter = 44, flags = 0, only = false } = {}) {
    checkDelimiter(delimiter);
    const size = 2 * bytes.length + 4;
    const [f, out] = this.place(bytes.length, size);
    new Uint8Array(this.x.memory.buffer).set(bytes, f);
    const end = this.x.clever_csv_write_field(f, BigInt(bytes.length), only ? 1 : 0, delimiter, flags,
      out, BigInt(size), 0n);
    if (BigInt.asUintN(64, end) >= NONE - 1n) throw new Error("the field is refused");
    return new Uint8Array(this.x.memory.buffer, out, Number(end)).slice();
  }
}

export class Table {
  constructor(csv, input, flags, tape) {
    Object.assign(this, { csv, input, flags, ...tape });
  }

  // The bytes of a field.
  bytes(row, column) {
    if (!(row >= 0 && row < this.records && column >= 0 && column < this.columns(row))) {
      throw new RangeError(`no field ${column} in record ${row}`);
    }
    const first = this.firsts ? this.firsts[row] : row * this.width;
    const k = first + column;
    let s = k === 0 ? this.from : (this.ends[k - 1] & ~ESCAPED) >>> 0;
    if (k > 0) {
      if (column > 0) s += 1;
      else {
        s += this.input[s] === 13 && this.input[s + 1] === 10 ? 2 : 1;
        if (this.flags & SKIP_BLANK) while (this.input[s] === 13 || this.input[s] === 10) s++;
      }
    }
    const x = this.ends[k];
    const e = (x & ~ESCAPED) >>> 0;
    const b = this.input;
    if (e - s < 2 || b[s] !== 34) return b.subarray(s, e);
    if (x < ESCAPED) return b.subarray(s + 1, e - 1);
    return this.csv.unescape(b.subarray(s, e));
  }

  columns(row) {
    if (!this.firsts) return this.width;
    return (row + 1 < this.records ? this.firsts[row + 1] : this.ends.length) - this.firsts[row];
  }

  get(row, column) {
    return new TextDecoder().decode(this.bytes(row, column));
  }
}
