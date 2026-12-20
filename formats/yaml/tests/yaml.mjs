// The tests' handle on the wasm: dist/clever_yaml.mjs (the shipped wrapper) over a file.
// CLEVER_YAML_WASM=path runs every test on another build (the gate: the direct route's).
import { readFileSync } from "node:fs";
import { createYaml } from "../dist/clever_yaml.mjs";
export { ERR, REASONS } from "../dist/clever_yaml.mjs";
export function open(path) {
  return createYaml(readFileSync(process.env.CLEVER_YAML_WASM || path));
}
