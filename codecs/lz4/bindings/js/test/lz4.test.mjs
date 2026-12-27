import assert from "node:assert/strict";
import { test } from "node:test";
import { load, Lz4Error } from "../index.mjs";

const lz4 = await load();
const same = (a, b) => assert.ok(Buffer.from(a).equals(b), `${a.length} and ${b.length} bytes`);
const throws = (f, code) => assert.throws(f, (e) => e instanceof Lz4Error && (code === undefined || e.code === code));
const noise = Uint8Array.from({ length: 200_000 }, (_, i) => Math.imul(i, 0x9e3779b1) >>> 13);
const inputs = [new Uint8Array(), Buffer.from("a"), Buffer.from("hello ".repeat(10_000)), new Uint8Array(1 << 20), noise];

test("block", () => {
  for (const data of inputs) {
    for (const level of [-5, 0, 3, 9, 12, 99]) {
      const c = lz4.compressBlock(data, { level });
      same(lz4.decompressBlock(c, data.length), data);
      if (data.length) throws(() => lz4.decompressBlock(c, data.length - 1));
    }
  }
  throws(() => lz4.decompressBlock(Uint8Array.of(255, 255), 100));
});

test("frame", () => {
  for (const data of inputs) {
    for (const level of [-5, 0, 3, 9, 12]) {
      for (const options of [{}, { storeSize: false }, { blockSizeId: 7, checksum: true },
        { blockChecksum: true, independentBlocks: true }]) {
        same(lz4.decompress(lz4.compress(data, { level, ...options })), data);
      }
    }
  }
});

test("concatenated frames and maxSize", () => {
  const c = Buffer.concat([lz4.compress(Buffer.from("ab")), lz4.compress(new Uint8Array(300_000))]);
  assert.equal(lz4.decompress(c, { maxSize: 300_002 }).length, 300_002);
  for (const maxSize of [0, 300_001]) throws(() => lz4.decompress(c, { maxSize }), 11);
  assert.throws(() => lz4.decompress(c, { maxSize: -1 }), RangeError);
});

test("invalid", () => {
  const c = lz4.compress(Buffer.from("hello ".repeat(100)), { checksum: true });
  const flipped = c.slice();
  flipped[c.length - 1] ^= 1;
  throws(() => lz4.decompress(flipped), 18);
  for (const b of [Buffer.from("not lz4!"), c.subarray(0, -1), c.subarray(0, 5)]) throws(() => lz4.decompress(b));
  throws(() => lz4.compress(c, { blockSizeId: 3 }), 2);
  assert.throws(() => lz4.compress("text"), TypeError);
});
