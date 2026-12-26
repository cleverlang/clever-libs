import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { test } from "node:test";
import * as zlib from "node:zlib";
import { load, ZstdError } from "../index.mjs";

const zstd = await load();
const same = (a, b) => assert.ok(Buffer.from(a).equals(b), `${a.length} and ${b.length} bytes`);
const throws = (f, code) => assert.throws(f, (e) => e instanceof ZstdError && (code === undefined || e.code === code));
const noise = Uint8Array.from({ length: 200_000 }, (_, i) => Math.imul(i, 0x9e3779b1) >>> 13);
const inputs = [new Uint8Array(), Buffer.from("a"), Buffer.from("hello ".repeat(10_000)), new Uint8Array(1 << 20), noise];

test("round trip", () => {
  for (const data of inputs) {
    for (const level of [0, 1, 3, 9, 19]) {
      const c = zstd.compress(data, { level, checksum: level === 9 });
      assert.equal(zstd.contentSize(c), data.length);
      same(zstd.decompress(c), data);
    }
  }
  assert.ok(zstd.compress(inputs[2]).length < 100);
});

test("against libzstd", { skip: !zlib.zstdCompressSync && "needs node:zlib's zstd" }, () => {
  for (const data of inputs) {
    same(zlib.zstdDecompressSync(zstd.compress(data)), data);
    same(zstd.decompress(zlib.zstdCompressSync(data)), data);
  }
});

test("concatenated frames and maxSize", () => {
  const c = Buffer.concat([zstd.compress(Buffer.from("ab")), zstd.compress(new Uint8Array(300_000))]);
  assert.equal(zstd.decompress(c, { maxSize: 300_002 }).length, 300_002);
  for (const maxSize of [0, 300_001]) throws(() => zstd.decompress(c, { maxSize }), 70);
  assert.throws(() => zstd.decompress(c, { maxSize: -1 }), RangeError);
});

test("invalid", () => {
  const c = zstd.compress(Buffer.from("hello ".repeat(100)), { checksum: true });
  const flipped = c.slice();
  flipped[c.length - 1] ^= 1;
  throws(() => zstd.decompress(flipped), 22);
  for (const b of [Buffer.from("not zstd"), c.subarray(0, -1), c.subarray(0, 10)]) throws(() => zstd.decompress(b));
  throws(() => zstd.contentSize(Buffer.from("not zstd")), 10);
  assert.throws(() => zstd.compress(c, { level: 20 }), RangeError);
  assert.throws(() => zstd.compress("text"), TypeError);
});

test("load from a compiled module", async () => {
  const module = await WebAssembly.compile(await readFile(new URL("../dist/zstd.wasm", import.meta.url)));
  same((await load(module)).decompress(zstd.compress(noise)), noise);
});
