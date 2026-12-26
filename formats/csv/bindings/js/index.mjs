// @cleverlang/csv: the module is loaded when this file is imported, so the functions are plain ones.
//
//     import { parse, validate } from "@cleverlang/csv"
//     parse('id,note\n1,"a, ""b"""\n').get(1, 1)    // 'a, "b"'
//
// A host that does not fetch modules at start-up (Cloudflare Workers) imports "@cleverlang/csv/core"
// and gives CleverCsv.load the bytes, or `new CleverCsv` the exports of an instance.
import { CleverCsv } from "./clever_csv.mjs";
export * from "./clever_csv.mjs";

async function read(url) {
  if (url.protocol === "file:") return (await import("node:fs/promises")).readFile(url);
  const answer = await fetch(url);
  if (!answer.ok) throw new Error(`${url}: ${answer.status}`);
  return answer.arrayBuffer();
}

async function wasm() {
  const packed = new URL("./dist/csv.wasm", import.meta.url);
  try {
    return await read(packed);
  } catch (e) {
    // in the repository: what tools/dist.sh made
    if (e?.code !== "ENOENT") throw e;
    try {
      return await read(new URL("../../out/dist/clever_csv.simd.wasm", import.meta.url));
    } catch {
      throw new Error(`${packed} is missing (in the repository: run formats/csv/tools/dist.sh)`, { cause: e });
    }
  }
}

const csv = await CleverCsv.load(await wasm());

export const validate = (text, delimiter, flags) => csv.validate(text, delimiter, flags);
export const parse = (text, delimiter, flags) => csv.parse(text, delimiter, flags);
export const unescape = (raw) => csv.unescape(raw);
export const writeField = (bytes, options) =>
  csv.field(typeof bytes === "string" ? new TextEncoder().encode(bytes) : bytes, options);
export default csv;
