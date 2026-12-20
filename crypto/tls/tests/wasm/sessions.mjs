// Exercise opt-in calls in both Wasm backends, including a retry on resumption.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { randomBytes } from "node:crypto";

for (const path of process.argv.slice(2)) {
  const mod = new WebAssembly.Module(readFileSync(path));
  const imports = {};
  for (const { module, name } of WebAssembly.Module.imports(mod)) {
    (imports[module] ??= {})[name] = () => { throw Error(name); };
  }
  const e = new WebAssembly.Instance(mod, imports).exports;
  let pos = Number(e.__heap_base.value);
  function alloc(n) {
    const start = pos;
    pos += Math.ceil(Number(n) / 16) * 16;
    if (pos > e.memory.buffer.byteLength) e.memory.grow(Math.ceil((pos - e.memory.buffer.byteLength) / 65536));
    return start;
  }
  function put(bytes) {
    const at = alloc(bytes.length);
    new Uint8Array(e.memory.buffer).set(bytes, at);
    return [at, BigInt(bytes.length)];
  }
  const file = name => put(readFileSync("tests/certs/" + name));
  const ca = file("ca.der"), leaf = file("ed25519.der"), client = file("client-ed25519.der");
  const [seed] = file("ed25519.seed"), key = alloc(64);
  const name = put(Buffer.from("localhost"));
  e.tls13_server_key(key, seed);
  const sl = e.tls13_state_size() + 12288n, wl = e.tls13_work_size(), kl = e.tls13_keys_size();
  const buffers = () => [alloc(sl), sl, alloc(wl), wl, alloc(kl)];
  const c = buffers(), s = buffers(), wire = alloc(40960);
  const pub = side => side.slice(0, 4);
  const move = (a, b) => {
    const n = e.tls13_output(...pub(a), wire, 40960n);
    assert(n > 0n && n <= 40960n);
    assert.equal(e.tls13_feed(...b, wire, n), n);
  };
  const size = e.tls13_session_size(), cm = alloc(size), sm = alloc(size);
  const cp = alloc(32), sp = alloc(32);
  let len = 0n;
  for (const mode of ["ticket", "resume", "auth"]) {
    assert.equal(e.tls13_server_new(...s, ...put(randomBytes(160)), ...leaf, key, 2n), 0n);
    const args = [...c, ...put(randomBytes(160)), ...name, ...ca, 3n, mode === "resume" ? 1n : 2n, 0n];
    if (mode === "auth") {
      assert.equal(e.tls13_client_new(...args), 0n);
      assert.equal(e.tls13_client_identity(...c, ...client, seed), 0n);
      assert.equal(e.tls13_server_require_client(...pub(s), ...ca, 0n), 0n);
    } else {
      assert.equal(e.tls13_client_session_new(...args, cm, len, cp, 100n), 0n);
      if (len) assert.equal(e.tls13_server_session(...s, sm, len, sp, 100n), 0n);
    }
    move(c, s);
    if (mode === "resume") { move(s, c); move(c, s); }
    move(s, c);
    move(c, s);
    for (const side of [c, s]) {
      const status = e.tls13_status(...pub(side));
      assert.equal(status & 9n, 1n);
      assert.equal(Boolean(status & (1n << 57n)), mode === "resume");
    }
    if (mode === "ticket") {
      len = e.tls13_server_ticket(...s, ...put(randomBytes(32)), 123n, 60n, 100n, sm, size, sp);
      assert.equal(len, 96n);
      move(s, c);
      assert.equal(e.tls13_client_ticket(...c, cm, size, cp), len);
    }
    assert.equal(e.tls13_close(...c), 0n);
    move(c, s);
    assert.equal(e.tls13_close(...s), 0n);
    move(s, c);
    for (const side of [c, s]) assert(new Uint8Array(e.memory.buffer, side[4], Number(kl)).every(b => !b));
  }
  console.log(path, "ticket, resumed hybrid retry, mTLS and erasure passed");
}
