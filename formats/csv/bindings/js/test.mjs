// node bindings/js/test.mjs, after tools/dist.sh
import assert from "node:assert/strict";
import csv, { CleverCsv, CsvError, FLEXIBLE, SKIP_BLANK, FORMULA_PREFIX, FORMULA_REJECT, parse, unescape,
  validate, writeField } from "@cleverlang/csv";
import * as core from "@cleverlang/csv/core";

const text = (b) => new TextDecoder().decode(b);
const bytes = (s) => new TextEncoder().encode(s);

const t = parse('\ufeffid,note\r\n1,"a, ""b"""\r\n2,é\r\n');
assert.deepEqual([t.records, t.width], [3, 2]);
assert.deepEqual([t.get(0, 0), t.get(1, 1), t.get(2, 1)], ["id", 'a, "b"', "é"]);
for (const [r, c] of [[3, 0], [0, 2], [-1, 0], [0, -1]]) assert.throws(() => t.get(r, c), RangeError);
assert.equal(parse("").records, 0);

const f = parse("a\n\n1;2;3\n\n4;5", 59, FLEXIBLE | SKIP_BLANK);
assert.deepEqual([0, 1, 2].map((r) => f.columns(r)), [1, 3, 2]);
assert.equal(f.get(2, 1), "5");

for (const g of [validate, parse]) {
  assert.throws(() => g('a,b\n1,"2"x\n'), (e) => e instanceof CsvError &&
    e.code === 5 && e.offset === 9 && e.row === 1 && e.column === 1);
  for (const d of [34, 10, 300, ","]) assert.throws(() => g("a", d), (e) => e.code === 2);
}
assert.equal(validate("a,b\n1,2\n"), 2);
assert.equal(validate("a,b\n".repeat(1e6)), 1e6); // the memory grows

assert.equal(text(unescape(bytes('"b ""c"""'))), 'b "c"');
assert.equal(text(writeField('a "b"')), '"a ""b"""');
assert.equal(text(writeField("", { only: true })), '""');
assert.equal(text(writeField("=1", { flags: FORMULA_PREFIX })), "'=1");
assert.throws(() => writeField("=1", { flags: FORMULA_REJECT }));
assert.ok(csv instanceof CleverCsv && core.CleverCsv === CleverCsv);
console.log("ok js");
