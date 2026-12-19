# clever-https

TLS 1.3 and plain TCP client streams in pure CleverLang 0.5 (0 C implementation files, 0 `unsafe` in `src/`).

`Tls` gives both transports the same `send`, `recv` and `close` operations.
Use `tlsConnect` for authenticated connections. `tcpConnect` is explicitly
plaintext; there is no automatic downgrade. Supply HTTP bytes yourself.

## Read the first response bytes

Add `https` as a path dependency pointing at this checkout. This example
prints **one read**, not necessarily a full HTTP head. A complete HTTP client
must keep reading according to the response framing.

```clever
import https.{tlsConnect, defaultAnchors, tlsAgain, tlsFail}

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val now = clock.wallNow() / 1000000000u64
  var t = tlsConnect(net, rng, b"pkg.cleverlang.org", 443u64, defaultAnchors(), now, 15000u64)
  if (!t.ok()) { err.println(t.err.utf8); return 1u8 }
  val sent = t.send(net, b"HEAD / HTTP/1.1\r\nHost: pkg.cleverlang.org\r\nConnection: close\r\n\r\n")
  var buf = Bytes.zeros(4096u64)
  val n = if (sent) { t.recv(net, buf, 15000u64) } else { tlsFail }
  t.close(net)
  if (n == tlsFail) { err.println(t.err.utf8); return 1u8 }
  if (n == tlsAgain || n == 0u64) { return 2u8 }
  out.write(buf.sub(0u64, n))
  0u8
}
```

`recv` returns a byte count, zero on closure, `tlsAgain` on timeout or
`tlsFail` on error. Check the sentinels before using the result as a length.
Call `close` even if an established connection has failed.

## Trust and time

`tlsOpen` checks a single DER anchor: the issuing CA or a pinned leaf.
`tlsConnect` tries the next anchor only when local verification reports
`unknown_ca`. A peer alert is not a request to change trust stores.
`defaultAnchors()` supplies GTS WE1 and WE2, not a system root store. There
is no intermediate-chain building. Supply the intended nonempty DNS name
and Unix seconds: an empty name skips the name check and zero time disables
validity-period checks.

## Architecture and verified invariants

[The law file](src/https_laws.clvr) has **16 proven bit-vector laws**.
They check the arithmetic and predicates below, not network behavior or the
end-to-end security of a TLS session.

| Boundary | BV laws | What they establish |
|---|---:|---|
| TLS records | 3 | The sealed length survives the wire field, the header and tag are accounted for, and a record fits the engine input slot. |
| Stream and status | 5 | Partial sends advance, feed preserves the suffix, counts exclude error sentinels and the peer bit distinguishes alert origins. |
| SNI and name matching | 4 | Nonempty name lengths fit the slot and nested lengths; a wildcard match leaves a nonempty suffix. |
| HTTP chunk and ALPN wire models | 4 | Hex accumulation detects lost high bits, a chunk leaves space for CRLF, and length-prefixed names fit the enclosing vector under the stated bound. |

The last row models formats only. This package does not decode HTTP chunks
or negotiate ALPN.

## Build and verify

Use `clever` with Lean and `cadical` on `PATH`. The [manifest](clever.toml)
expects `../clever-tls13` and its configured `crypto` dependency. From the
repository root, check the library, prove its own laws and build the included
[GET client](examples/get/main.clvr) for Apple silicon:

```sh
clever check src/tls.clvr
clever check src/https_laws.clvr
clever prove src/https_laws.clvr -o /tmp/https.proofs.json
clever laws src/https_laws.clvr --vacuity -n 100 --seed 1
clever check examples/get/main.clvr
clever c examples/get/main.clvr --exe --platform darwin-arm64 --llvm --cleverlibc -o get
```

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`). See also [NOTICE](NOTICE).
