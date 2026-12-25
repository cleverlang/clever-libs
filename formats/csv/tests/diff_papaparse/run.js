// Development harness for tests/differential.py: reads its case lines (tests/driver/model.py)
// and prints what PapaParse makes of each. Bytes are passed as latin-1 characters; a UTF-8 BOM
// is removed first, because PapaParse only knows it as one character. The third word of an
// answer lists PapaParse's error codes.
"use strict";
const Papa = require("papaparse");

const lines = require("fs").readFileSync(0, "utf8").split("\n").slice(0, -1);
const out = lines.map((line) => {
  const words = line.split(" ");
  let text = Buffer.from(words[6], "hex").toString("latin1");
  if (text.startsWith("\xef\xbb\xbf")) text = text.slice(3);
  const result = Papa.parse(text, {
    delimiter: String.fromCharCode(Number(words[1])),
    skipEmptyLines: false,
  });
  const table = result.data
    .map((r) => "[" + r.map((f) => "x" + Buffer.from(f, "latin1").toString("hex")).join(",") + "]")
    .join("");
  const errors = [...new Set(result.errors.map((e) => e.code))].join(",");
  return "OK " + table + (errors ? " " + errors : "");
});
process.stdout.write(out.map((l) => l + "\n").join(""));
