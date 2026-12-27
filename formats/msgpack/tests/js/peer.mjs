// The @msgpack/msgpack peer of tests/peers.py: one hex message per line in; per line out, what
// it decoded (the canonical text of peers.py, floats as f64 bits with one NaN: a JavaScript
// number keeps neither a float's width nor its NaN payload) and its own re-encoding in hex.
import { readFileSync } from "node:fs";
import { decode, encode, ExtData, ExtensionCodec, decodeTimestampToTimeSpec } from "@msgpack/msgpack";

class Stamp { constructor(data) { this.data = data; } }
const codec = new ExtensionCodec();
// type -1 is kept as bytes so that nanoseconds survive (a Date has milliseconds)
codec.register({
  type: -1,
  encode: (v) => (v instanceof Stamp ? v.data : null),
  decode: (data) => new Stamp(data.slice()),
});
const options = { extensionCodec: codec, useBigInt64: true };

const hex = (u) => Buffer.from(u).toString("hex");
const int = (v) => (v < 0 ? `i${v}` : `u${v}`);
function f64(v) {
  const b = Buffer.alloc(8);
  b.writeDoubleBE(v);
  return "f64:" + (Number.isNaN(v) ? "7ff8000000000000" : b.toString("hex"));
}
function text(v) {
  if (v === null) return "n";
  if (typeof v === "boolean") return v ? "T" : "F";
  if (typeof v === "bigint") return int(v);
  if (typeof v === "number") return Number.isInteger(v) ? int(v) : f64(v);
  if (typeof v === "string") return "s" + hex(Buffer.from(v, "utf8"));
  if (v instanceof Uint8Array) return "b" + hex(v);
  if (Array.isArray(v)) return "[" + v.map(text).join(",") + "]";
  if (v instanceof Stamp) {
    const { sec, nsec } = decodeTimestampToTimeSpec(v.data);
    return `t${sec}:${nsec}`;
  }
  if (v instanceof ExtData) return `e${v.type}:${hex(v.data)}`;
  return "{" + Object.entries(v).map(([k, x]) => text(k) + ":" + text(x)).join(",") + "}";
}

const out = [];
for (const line of readFileSync(0, "utf8").split("\n")) {
  if (!line) continue;
  const v = decode(Buffer.from(line, "hex"), options);
  out.push(text(v) + "\t" + hex(encode(v, options)));
}
process.stdout.write(out.join("\n") + "\n");
