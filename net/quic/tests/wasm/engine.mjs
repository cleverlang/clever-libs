// Link the freestanding C test client to the actual distribution module.
// Its data and stack start at 1 MiB, above Clever's stack and constants.
import fs from 'node:fs';
const load = path => new WebAssembly.Module(fs.readFileSync(path));
const module = load(process.argv[2]);
if (WebAssembly.Module.imports(module).length) throw Error('unexpected QUIC imports');
const lib = new WebAssembly.Instance(module, {}).exports;
if (Number(lib.__heap_base.value) > 1048576) throw Error('test client overlaps library');
lib.memory.grow(32);
const client = new WebAssembly.Instance(load(process.argv[3]), {
  env: { ...lib, fail: line => { throw Error('engine.c:' + line); } }
});
console.log('   wasm engine: ' + client.exports.run() + ' checks');
