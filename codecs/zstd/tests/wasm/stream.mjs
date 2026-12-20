// Exercise the mutable count pointers and a match crossing the prefix end.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

for (const path of process.argv.slice(2)) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const {module, name} of WebAssembly.Module.imports(mod)) {
    imports[module] ??= {};
    imports[module][name] = () => { throw Error(name); };
  }
  const ex = new WebAssembly.Instance(mod, imports).exports;
  const cs = ex.clever_zstd_cstream_size(3), ds = ex.clever_zstd_dstream_size();
  const base = Math.ceil(Number(ex.__heap_base.value)/16)*16;
  const count = base, made = base+8, dict = base+16, src = dict+512;
  const len = 262177, wire = src+len, out = wire+len+256;
  const state = Math.ceil((out+len)/16)*16;
  ex.memory.grow(Math.ceil((state+Number(ds))/65536));
  const buf = new Uint8Array(ex.memory.buffer), view = new DataView(buf.buffer);
  for (let i=0; i<512; ++i) buf[dict+i] = i*59 + (i>>3);
  for (let i=0; i<len; ++i) buf[src+i] = buf[dict+(i%512)];
  const get = p => Number(view.getBigUint64(p,true));
  assert.equal(ex.clever_zstd_cstream_init_using_dict(state,cs,3,1,dict,512n),0n);
  let i = 0, z = 0, r;
  while (i<len) {
    r = ex.clever_zstd_compress_stream(state,cs,wire+z,7n,src+i,BigInt(len-i),count,made);
    assert(r>0n && get(count)+get(made)>0);
    i += get(count);
    z += get(made);
  }
  do {
    r = ex.clever_zstd_end_stream(state,cs,wire+z,1n,made);
    assert(r>=0n && get(made)<=1);
    z += get(made);
  } while (r);
  assert(z<512);
  assert.equal(ex.clever_zstd_dstream_init(state,ds,dict,512n),0n);
  let op = 0;
  i = 0;
  do {
    r = ex.clever_zstd_decompress_stream(state,ds,out+op,63n,wire+i,i<z ? 1n : 0n,count,made);
    assert(r>=0n && get(count)+get(made)>0);
    i += get(count);
    op += get(made);
  } while (r);
  assert.equal(i,z);
  assert.equal(op,len);
  assert.deepEqual(buf.subarray(out,out+len),buf.subarray(src,src+len));
  console.log(path, "stream round trip OK");
}
