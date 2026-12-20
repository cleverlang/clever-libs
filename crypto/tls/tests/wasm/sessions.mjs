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
  const drain = side => {
    const n = e.tls13_output(...pub(side), wire, 40960n);
    assert(n > 0n && n <= 40960n);
    return Buffer.from(new Uint8Array(e.memory.buffer, wire, Number(n)));
  };
  const feed = (side, bytes, ms) => {
    const input = put(bytes);
    const used = ms === undefined ? e.tls13_feed(...side, ...input) : e.tls13_feed_at(...side, ...input, ms);
    assert.equal(used, input[1]);
  };
  const move = (a, b, ms) => feed(b, drain(a), ms);
  const status = side => e.tls13_status(...pub(side));
  const alert = side => (status(side) >> 8n) & 511n;
  const zero = (side, at, n) => new Uint8Array(e.memory.buffer, side[4] + at, n).every(b => !b);
  const size = e.tls13_session_size(), cm = alloc(size), sm = alloc(size);
  const cp = alloc(32), sp = alloc(32);
  let len = 0n;
  const server = group => assert.equal(e.tls13_server_new(...s, ...put(randomBytes(160)), ...leaf, key, group), 0n);
  const args = shares => [...c, ...put(randomBytes(160)), ...name, ...ca, 3n, shares, 0n];
  const cached = shares => assert.equal(e.tls13_client_session_new(...args(shares), cm, len, cp, len ? 61001n : 1000n), 0n);
  for (const mode of ["ticket", "resume", "expire", "auth", "reject"]) {
    server(2n);
    const retry = mode === "resume" || mode === "expire";
    if (mode === "auth" || mode === "reject") {
      assert.equal(e.tls13_client_new(...args(2n)), 0n);
      if (mode === "auth") assert.equal(e.tls13_client_identity(...c, ...client, seed), 0n);
      assert.equal(e.tls13_server_require_client(...pub(s), ...ca, 0n), 0n);
    } else {
      cached(retry ? 1n : 2n);
      if (len) assert.equal(e.tls13_server_session(...s, sm, len, sp, 61001n), 0n);
    }
    const first = drain(c);
    feed(s, first);
    if (retry) {
      // One SHA-256 binder follows the age field.
      assert.equal(first.readUInt32BE(first.length - 39), 10124);
      move(s, c, mode === "expire" ? 111000n : 62000n);
      const second = drain(c);
      if (mode === "expire") {
        assert.equal(second.subarray(-6).toString("hex"), "002d00020101");
        assert(zero(c, 2976, 32));
      } else assert.equal(second.readUInt32BE(second.length - 39), 11123);
      feed(s, second);
    }
    assert(zero(s, 2848, 32) && zero(s, 2752, 32));
    move(s, c);
    move(c, s);
    if (mode === "reject") {
      assert.equal(alert(s), 116n);
      assert.equal(e.tls13_write(...c, ...put(Buffer.from("ping"))), 4n);
      assert.equal(e.tls13_pending(...pub(c)), 26n);
      move(s, c);
      assert.equal(alert(c), 372n);
      assert.equal(e.tls13_pending(...pub(c)), 0n);
      assert.equal(e.tls13_output(...pub(c), wire, 40960n), 0n);
      assert(zero(c, 0, Number(kl)));
      continue;
    }
    for (const side of [c, s]) {
      assert.equal(status(side) & 9n, 1n);
      assert.equal(Boolean(status(side) & (1n << 57n)), mode === "resume");
      assert(zero(side, 0, 192) && zero(side, 1056, 1728) && zero(side, 2848, 32));
      if (mode === "auth") assert(zero(side, 3008, 32));
    }
    if (mode === "ticket") {
      len = e.tls13_server_ticket(...s, ...put(randomBytes(32)), 123n, 60n, 51000n, sm, size, sp);
      assert.equal(len, 96n);
      assert(zero(s, 3008, 32));
      const ticket = drain(s);
      feed(c, ticket.subarray(0, -1), 50000n);
      assert.equal(e.tls13_feed_at(...c, wire, 0n, 49999n), -255n);
      feed(c, ticket.subarray(-1), 51000n);
      assert.equal(e.tls13_client_ticket(...c, cm, size, cp), len);
      assert.equal(new DataView(e.memory.buffer).getBigUint64(cm, true), 51000n);
    }
    const [a, b] = retry ? [s, c] : [c, s];
    assert.equal(e.tls13_close(...a), 0n);
    move(a, b);
    for (const side of [c, s]) {
      assert(zero(side, retry ? 2816 : 2784, 32));
      assert(!zero(side, retry ? 2784 : 2816, 32));
    }
    assert.equal(e.tls13_close(...b), 0n);
    move(b, a);
    for (const side of [c, s]) assert(zero(side, 0, Number(kl)));
  }

  // Insert early_data immediately before the final PSK extension. The server
  // has no cache entry and only the flight up to ServerHello2 is under test.
  function startRetry() {
    server(2n);
    cached(1n);
    const hello = drain(c), psk = hello.length - 79;
    assert.equal(hello.readUInt16BE(psk), 41);
    for (const off of [3, 7, 84]) hello.writeUInt16BE(hello.readUInt16BE(off) + 4, off);
    feed(s, Buffer.concat([hello.subarray(0, psk), Buffer.from([0, 42, 0, 0]), hello.subarray(psk)]));
    assert.equal(status(s) & 24n, 16n);
    move(s, c, 62000n);
  }
  const early = n => Buffer.concat([Buffer.from([23, 3, 3, n >> 8, n & 255]), Buffer.alloc(n)]);
  startRetry();
  feed(s, early(16640));
  move(c, s);
  assert.equal(status(s) & 8n, 0n);
  assert(e.tls13_pending(...pub(s)) > 0n);
  feed(s, early(17));
  assert.equal(alert(s), 20n); // discard ended at CH2
  startRetry();
  for (let i = 0; i < 4; i++) feed(s, early(16379));
  assert.equal(status(s) & 8n, 0n);
  feed(s, early(17));
  assert.equal(alert(s), 10n);

  // Selected PSK with the X25519 share removed from ServerHello.
  server(1n);
  cached(1n);
  assert.equal(e.tls13_server_session(...s, sm, len, sp, 61001n), 0n);
  move(c, s);
  const sh = drain(s), end = sh.readUInt16BE(3) + 5;
  assert.equal(sh.readUInt16BE(87), 51);
  assert.equal(sh.readUInt16BE(127), 41);
  for (const off of [3, 7, 79]) sh.writeUInt16BE(sh.readUInt16BE(off) - 40, off);
  feed(c, Buffer.concat([sh.subarray(0, 87), sh.subarray(127, end)]));
  assert.equal(alert(c), 47n);
  console.log(path, "ticket clocks, retry, expiry, early discard, PSK alerts, mTLS, fatal output and erasure passed");
}
