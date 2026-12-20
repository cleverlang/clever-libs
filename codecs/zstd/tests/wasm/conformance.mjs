// Link the same test client used by ASan directly to the Wasm codec's public ABI.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const [client, ...paths] = process.argv.slice(2);
const tests = new WebAssembly.Module(readFileSync(client));
for (const path of paths) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const {module, name} of WebAssembly.Module.imports(mod)) {
    imports[module] ??= {};
    imports[module][name] = () => { throw Error(name); };
  }
  const codec = new WebAssembly.Instance(mod, imports).exports;
  // The test client's data starts at 4 MiB, above the codec's stack and static data.
  assert(codec.__heap_base.value <= 4 * 1024 * 1024);
  codec.memory.grow(384);
  const fail = line => { throw Error(path + " failed at conformance.c:" + line); };
  const test = new WebAssembly.Instance(tests, {env: {...codec, fail}});
  console.log(path, test.exports.conformance(), "conformance cases passed");
}
