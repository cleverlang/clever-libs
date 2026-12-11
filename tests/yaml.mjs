// The tests' handle on the wasm: dist/clever_yaml.mjs (the shipped wrapper) over a file.
import { readFileSync } from "node:fs";
import { createYaml } from "../dist/clever_yaml.mjs";
export { ERR, REASONS } from "../dist/clever_yaml.mjs";
export function open(path) {
  return createYaml(readFileSync(path));
}
