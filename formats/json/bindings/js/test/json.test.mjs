import assert from "node:assert/strict";
import { test } from "node:test";
import { load, JsonError } from "../index.mjs";

const json = await load();
const throws = (f, code) => assert.throws(f, (e) => e instanceof JsonError && e.code === code);
const text = (b) => new TextDecoder().decode(b);
const TEXT = `{"a": [1, -2, 18446744073709551615, 1.5e300, true, false, null, -0.0, 9007199254740993],
 "b": {"é\\n": "x\\u00e9\\ud83d\\ude00", "": {}}, "c/d": [], "e~f": [[[]], {"k": [0]}]}`;
const deep = (n) => "[".repeat(n) + "]".repeat(n);

test("validate", () => {
  for (const s of [TEXT, "1", '""', " [ ] ", deep(1024)]) {
    json.validate(s);
    assert.equal(json.isValid(new TextEncoder().encode(s)), true);
  }
  for (const [s, code] of [["", 8], ["[1,]", 8], ["{} {}", 8], ['"a', 7], ['"\\x"', 5], ["01", 9], ["1e999", 10],
    ["nul", 11], [deep(1025), 12], ['"\\ud800"', 6], ['"\ud800"', 6], [Uint8Array.of(34, 255, 34), 3]]) {
    assert.equal(json.isValid(s), false);
    throws(() => json.validate(s), code);
    throws(() => json.parse(s), code);
  }
});

test("toJS", () => {
  const got = json.parse(TEXT).root.toJS();
  assert.equal(got.a[2], 2n ** 64n - 1n);
  assert.equal(got.a[8], 9007199254740993n);
  got.a[2] = Number(got.a[2]);
  got.a[8] = Number(got.a[8]);
  assert.deepStrictEqual(got, JSON.parse(TEXT));
  for (const s of ["1", '"x"', "null", '{"a":1,"a":[2]}', '{"__proto__": {"x": 1}}', deep(1024)]) {
    assert.deepStrictEqual(json.parse(s).root.toJS(), JSON.parse(s));
  }
});

test("query", () => {
  const doc = json.parse(TEXT);
  const other = json.parse('{"a": "another document"}'); // takes doc's place in memory
  const root = doc.root;
  assert.deepEqual([...root.members()].map(([k, v]) => [k, v.kind]),
    [["a", "array"], ["b", "object"], ["c/d", "array"], ["e~f", "array"]]);
  assert.equal(root.get("a").at(1).toJS(), -2);
  assert.equal(other.root.get("a").toJS(), "another document");
  assert.equal(root.get("b").get("é\n").toJS(), "xé😀");
  json.validate("[1, 2, 3]");
  assert.equal(doc.pointer("/e~0f/1/k/0").toJS(), 0);
  assert.equal(doc.pointer("").kind, "object");
  assert.equal([...root.get("a").elements()].length, 9);
  for (const v of [root.get("x"), root.at(0), root.get("a").at(9), root.get("a").at(-1), doc.pointer("/a/9")]) {
    assert.equal(v, undefined);
  }
  throws(() => doc.pointer("a"), 13);
  assert.deepEqual(JSON.parse(text(doc.toJSONBytes())), JSON.parse(TEXT));
  assert.equal(text(other.toJSONBytes()), '{"a":"another document"}');
});

test("minify", () => {
  assert.equal(text(json.minify(' { "a b" : [ 1 , 2 ] } ')), '{"a b":[1,2]}');
  assert.equal(json.minify("").length, 0);
  throws(() => json.minify('"a'), 7);
});

test("a large document", () => {
  const big = JSON.stringify(Array.from({ length: 50_000 }, (_, i) => ({ id: i, name: `n${i}`, x: i / 7 })));
  const doc = json.parse(big);
  assert.equal(doc.pointer("/49999/name").toJS(), "n49999");
  assert.equal(text(doc.toJSONBytes()), big);
});
