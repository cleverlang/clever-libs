// A small JS wrapper around the clever-yaml wasm (C ABI): buffers are allocated once and
// regrown on E_WS / E_SB / E_OUT. Used by the tests and the benchmark.
import { readFileSync } from "node:fs";

export const ERR = { WS: 63, SB: 64, OUT: 65 };

// js-yaml's reasons by code ("..." marks a part js-yaml fills in); codes past 56 are ours
export const REASONS = {
  1: "null byte is not allowed in input",
  2: "a line break is expected",
  3: "directive name must not be less than one character in length",
  4: "duplication of %YAML directive",
  5: "YAML directive accepts exactly one argument",
  6: "ill-formed argument of the YAML directive",
  7: "unacceptable YAML version of the document",
  8: "TAG directive accepts exactly two arguments",
  9: "ill-formed tag handle (first argument) of the TAG directive",
  10: "there is a previously declared suffix for \"...\" tag handle",
  11: "ill-formed tag prefix (second argument) of the TAG directive",
  12: "tag prefix is malformed: ...",
  13: "directives end mark is expected",
  14: "the stream contains non-printable characters",
  15: "expected valid JSON character",
  16: "cannot merge mappings; the provided source object is unacceptable",
  17: "nested arrays are not supported inside keys",
  18: "duplicated mapping key",
  19: "unexpected end of the document within a single quoted scalar",
  20: "unexpected end of the stream within a single quoted scalar",
  21: "expected hexadecimal character",
  22: "unknown escape sequence",
  23: "unexpected end of the document within a double quoted scalar",
  24: "unexpected end of the stream within a double quoted scalar",
  25: "missed comma between flow collection entries",
  26: "expected the node content, but found ','",
  27: "unexpected end of the stream within a flow collection",
  28: "repeat of a chomping mode identifier",
  29: "bad explicit indentation width of a block scalar; it cannot be less than one",
  30: "repeat of an indentation width identifier",
  31: "tab characters must not be used in indentation",
  32: "bad indentation of a sequence entry",
  33: "incomplete explicit mapping pair; a key node is missed; ...",
  34: "a whitespace character is expected after the key-value separator within a block mapping",
  35: "can not read an implicit mapping pair; a colon is missed",
  36: "can not read a block mapping entry; a multiline key may not be an implicit key",
  37: "bad indentation of a mapping entry",
  38: "duplication of a tag property",
  39: "unexpected end of the stream within a verbatim tag",
  40: "named tag handle cannot contain such characters",
  41: "tag suffix cannot contain exclamation marks",
  42: "tag suffix cannot contain flow indicator characters",
  43: "tag name cannot contain such characters: ...",
  44: "tag name is malformed: ...",
  45: "undeclared tag handle \"...\"",
  46: "duplication of an anchor property",
  47: "name of an anchor node must contain at least one character",
  48: "name of an alias node must contain at least one character",
  49: "unidentified alias \"...\"",
  50: "alias node should not have any properties",
  51: "unacceptable node kind for !<?> tag; it should be \"scalar\", not \"...\"",
  52: "unknown tag !<...>",
  53: "unacceptable node kind for !<...> tag; it should be \"...\", not \"...\"",
  54: "cannot resolve a node with !<...> explicit tag",
  55: "end of the stream or a document separator is expected",
  56: "expected a single document in the stream, but found more",
  57: "a node contains itself (JSON.stringify: \"Converting circular structure to JSON\")",
  58: "aliases expand past the node limit (billion laughs)",
  59: "nesting deeper than MAX_DEPTH (js-yaml: a RangeError at some depth)",
  60: "load of a stream with no document (js-yaml: undefined)",
  61: "the input is not UTF-8",
  62: "the input is 2^31 bytes or more",
  63: "the workspace (words) is too small: retry with more",
  64: "the string buffer is too small: retry with more",
  65: "the output buffer is too small (the header has the size needed)",
  66: "the JSON text is not JSON (JSON.parse would throw)",
  67: "a step bound ran out (never seen; a bug if it is)",
  68: "more than MAX_TAG_DIRECTIVES %TAG directives in one document",
  69: "!!float on a node that is not a string (js-yaml: a TypeError)",
};


export function open(path) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const ex = new WebAssembly.Instance(mod, {}).exports;
  const heap = Math.ceil(Number(ex.__heap_base.value) / 64) * 64;
  // regions: src | ws | sb | out, carved from one growing memory
  let cap = { src: 0, ws: 0, sb: 0, out: 0 };
  let at = { src: 0, ws: 0, sb: 0, out: 0 };
  const layout = () => {
    let p = heap;
    for (const k of ["src", "ws", "sb", "out"]) { at[k] = p; p += Math.ceil((k === "ws" ? cap[k] * 8 : cap[k]) / 64) * 64 + 64; }
    const need = Math.ceil(p / 65536) - ex.memory.buffer.byteLength / 65536;
    if (need > 0) ex.memory.grow(need);
  };
  const ensure = (want) => {
    let grow = false;
    for (const k in want) if (want[k] > cap[k]) { cap[k] = want[k]; grow = true; }
    if (grow) layout();
  };
  const enc = new TextEncoder(), dec = new TextDecoder();
  const isErr = (r) => r > 0xFFFFFFFFFFFF0000n;
  const code = (r) => Number(0n - r & 0xFFFFFFFFFFFFFFFFn);

  // YAML text (string or bytes) -> { json } or { error: {code, line, column, position} }
  function toJson(text, { indent = 2, all = false, limit = 0 } = {}) {
    const src = typeof text === "string" ? enc.encode(text) : text;
    const n = src.length;
    ensure({ src: n, ws: Number(ex.clever_yaml_ws_size(BigInt(n))), sb: Number(ex.clever_yaml_sb_size(BigInt(n))), out: 3 * n + 64 });
    new Uint8Array(ex.memory.buffer, at.src, n).set(src);
    const flags = BigInt(indent | (all ? 16 : 0));
    for (let tries = 0; tries < 40; tries++) {
      const r = BigInt.asUintN(64, ex.clever_yaml_to_json(at.src, BigInt(n), at.ws, BigInt(cap.ws), at.sb, BigInt(cap.sb), at.out, BigInt(cap.out), flags, BigInt(limit)));
      if (!isErr(r)) return { json: dec.decode(new Uint8Array(ex.memory.buffer, at.out, Number(r))) };
      const c = code(r);
      if (c === ERR.WS) { ensure({ ws: cap.ws * 2 }); new Uint8Array(ex.memory.buffer, at.src, n).set(src); continue; }
      if (c === ERR.SB) { ensure({ sb: cap.sb * 2 }); new Uint8Array(ex.memory.buffer, at.src, n).set(src); continue; }
      if (c === ERR.OUT) {
        const need = Number(BigInt.asUintN(64, ex.clever_yaml_needed(at.ws, BigInt(cap.ws))));
        ensure({ out: need + 64 }); new Uint8Array(ex.memory.buffer, at.src, n).set(src); continue;
      }
      return { error: {
        code: c,
        line: Number(ex.clever_yaml_error_line(at.ws, BigInt(cap.ws))),
        column: Number(BigInt.asIntN(64, ex.clever_yaml_error_column(at.ws, BigInt(cap.ws), at.src, BigInt(n)))),
        position: Number(ex.clever_yaml_error_position(at.ws, BigInt(cap.ws), at.src, BigInt(n))),
      } };
    }
    throw new Error("clever-yaml: buffers kept growing");
  }

  // JSON text -> YAML text (js-yaml dump with lineWidth -1, noRefs) or { error }
  function toYaml(text) {
    const src = typeof text === "string" ? enc.encode(text) : text;
    const n = src.length;
    ensure({ src: n, ws: Number(ex.clever_yaml_ws_size(BigInt(n))), sb: Number(ex.clever_yaml_sb_size(BigInt(n))), out: 2 * n + 64 });
    new Uint8Array(ex.memory.buffer, at.src, n).set(src);
    for (let tries = 0; tries < 40; tries++) {
      const r = BigInt.asUintN(64, ex.clever_yaml_json_to_yaml(at.src, BigInt(n), at.ws, BigInt(cap.ws), at.sb, BigInt(cap.sb), at.out, BigInt(cap.out)));
      if (!isErr(r)) return { yaml: dec.decode(new Uint8Array(ex.memory.buffer, at.out, Number(r))) };
      const c = code(r);
      if (c === ERR.WS) { ensure({ ws: cap.ws * 2 }); new Uint8Array(ex.memory.buffer, at.src, n).set(src); continue; }
      if (c === ERR.SB) { ensure({ sb: cap.sb * 2 }); new Uint8Array(ex.memory.buffer, at.src, n).set(src); continue; }
      if (c === ERR.OUT) {
        const need = Number(BigInt.asUintN(64, ex.clever_yaml_needed(at.ws, BigInt(cap.ws))));
        ensure({ out: need + 64 }); new Uint8Array(ex.memory.buffer, at.src, n).set(src); continue;
      }
      return { error: { code: c, position: Number(BigInt.asUintN(64, ex.clever_yaml_json_error_pos(at.ws, BigInt(cap.ws)))) } };
    }
    throw new Error("clever-yaml: buffers kept growing");
  }
  return { ex, toJson, toYaml };
}
