import assert from "node:assert/strict";
import { test } from "node:test";
import { load, Utf8Error } from "../index.mjs";

const utf8 = await load();
const encode = (s) => new TextEncoder().encode(s);

test("valid", () => {
  for (const s of ["", "abc", "aé€😀", "\0", "\u{10ffff}", "é".repeat(100_000)]) {
    const b = encode(s);
    assert.equal(utf8.isValid(b), true);
    utf8.validate(b.buffer);
    assert.equal(utf8.count(b), [...s].length);
    assert.equal(utf8.utf16Length(Buffer.from(b)), s.length);
  }
});

test("invalid", () => {
  for (const [b, code, position] of [[[97, 98, 255], 1, 2], [[0xe2, 0x82], 2, 0], [[97, 0x80], 3, 1],
    [[0xc0, 0xaf], 4, 0], [[0xf4, 0x90, 0x80, 0x80], 5, 0], [[120, 121, 122, 0xed, 0xa0, 0x80], 6, 3]]) {
    const data = Uint8Array.from(b);
    assert.equal(utf8.isValid(data), false);
    for (const f of ["validate", "count", "utf16Length"]) {
      assert.throws(() => utf8[f](data), (e) => e instanceof Utf8Error && e.code === code && e.position === position);
    }
  }
});

test("against TextDecoder", () => {
  const base = encode("aé€😀 plain text, then ünï");
  const decoder = new TextDecoder("utf-8", { fatal: true, ignoreBOM: true });
  for (let i = 0; i < base.length; i++) {
    for (let b = 0; b < 256; b++) {
      const v = base.slice();
      v[i] = b;
      let want = true;
      try { decoder.decode(v); } catch { want = false; }
      assert.equal(utf8.isValid(v), want);
    }
  }
});

test("arguments", () => assert.throws(() => utf8.isValid("abc"), TypeError));
