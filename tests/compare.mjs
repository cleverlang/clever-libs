// js-yaml 4.1.0 as the reference: what clevertools computes, and whether ours agrees.
import { REASONS } from "./yaml.mjs";
import yaml from "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules/js-yaml/index.js";
yaml.__path = "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules/js-yaml/index.js";
export { yaml };

// clevertools' YAML -> JSON: JSON.stringify(yaml.load(text), null, 2) (all: loadAll's array)
export function reference(text, { all = false, indent = 2 } = {}) {
  try {
    const v = all ? yaml.loadAll(text) : yaml.load(text);
    if (v === undefined) return { none: true };
    return { json: JSON.stringify(v, null, indent) };
  } catch (e) {
    if (e instanceof yaml.YAMLException) return { error: { reason: e.reason, line: e.mark?.line, column: e.mark?.column } };
    if (e instanceof RangeError) return { error: { reason: "RangeError" } };
    if (e instanceof TypeError && /circular/.test(e.message)) return { error: { reason: "circular" } };
    return { error: { reason: "other: " + e.message } };
  }
}

const head = (r) => r.split(/\.\.\.|"|: |;/)[0].trim();

// does `got` (Y.toJson's) say what `ref` says? an error must have js-yaml's reason and mark
export function agree(ref, got) {
  if (ref.json !== undefined) return got.json === ref.json;
  if (ref.none) return got.error?.code === 60;
  if (!got.error) return false;
  const r = ref.error.reason;
  if (r === "RangeError") return got.error.code === 59;
  if (r === "circular") return got.error.code === 57;
  // !!float on a node js-yaml already resolved to a number: its resolver throws a TypeError
  if (r === "other: data.replace is not a function") return got.error.code === 69;
  const ours = REASONS[got.error.code] ?? "?";
  if (!r.startsWith(head(ours)) && head(r) !== head(ours)) return false;
  if (ref.error.line === undefined) return true;
  return got.error.line === ref.error.line && got.error.column === ref.error.column;
}
