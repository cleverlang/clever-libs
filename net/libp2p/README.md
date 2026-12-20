# clever-libp2p

A sans-I/O **libp2p** stack in CleverLang with bounded, caller-owned state. Live TCP tests cover both directions with **rust-libp2p 0.57.1**. QUIC-v1 is experimental.

- The core in `src/` uses no `unsafe` or `extern`. Its exports require `@noabort(strict)`. Socket drivers live outside the core.
- Verification covers the specific laws, Noise secret-flow analysis and compiled artifacts listed below.
- [Benchmarks](BENCHMARKS.md) include a single-threaded, full-duplex TCP workload and separate publish/enqueue measurements.

## Implemented Stack (`src/`)

| Module | Scope | Key Properties |
|---|---|---|
| [src/varint.clvr](src/varint.clvr) | Canonical unsigned LEB128 varints + length-prefixed framing | `<= 63` bits, `<= 9` bytes, rejects overlong & length bombs (`5/5` kernel laws proven) |
| [src/peer_id.clvr](src/peer_id.clvr) | Ed25519 `PeerId`, `crypto.pb.PublicKey`, Base58btc | Identity multihash (`0x00 0x24 ...`), radix-`58^5` + LUT codec, byte-exact with `rust-libp2p` |
| [src/multiaddr.clvr](src/multiaddr.clvr) | Text & binary `multiaddr` codec | Single-pass `/ip4`, `/ip6` (RFC 5952), `/dns{,4,6}`, `/tcp`, `/udp`, `/quic-v1`, `/p2p`, `/tls`, `/noise`. Code 467 (`/yamux`) is a private extension |
| [src/multistream.clvr](src/multistream.clvr) | `multistream-select 1.0.0` | Interactive & optimistic dialer/listener, `/na`, `ls`, exact byte consumption |
| [src/noise_xx.clvr](src/noise_xx.clvr) | `Noise_XX_25519_ChaChaPoly_SHA256` | Rev 34 handshake + libp2p Ed25519 identity payload + `Secret<U8>` keys |
| [src/yamux.clvr](src/yamux.clvr) | Yamux v1.0.0 stream multiplexer | `Data`, `WindowUpdate`, `Ping`, `GoAway`, flow-control & parity enforcement |
| [src/quic_transport.clvr](src/quic_transport.clvr) | libp2p QUIC-v1 (`/quic-v1`) | Built on `clever-quic` + `clever-tls13` + X.509 OID `1.3.6.1.4.1.53594.1.1` |
| [src/identify.clvr](src/identify.clvr) | `/ipfs/id/1.0.0` | Full Protobuf codec + varint framing via `clever-proto` |
| [src/ping.clvr](src/ping.clvr) | `/ipfs/ping/1.0.0` | 32-byte echo state machine + RTT tracking |
| [src/kademlia.clvr](src/kademlia.clvr) | `/ipfs/kad/1.0.0` | Protobuf codec, SHA-256 XOR metric, 256 k-buckets (`K=20`), LRU + `alpha=3` lookup |
| [src/scoring.clvr](src/scoring.clvr) | GossipSub v1.1 Peer Scoring | `P1`–`P7` in overflow-safe `10^6` fixed-point `I64` arithmetic + thresholds |
| [src/gossipsub.clvr](src/gossipsub.clvr) | `/meshsub/1.1.0` & `/meshsub/1.2.0` | Full RPC codec incl. v1.2 `IDONTWANT`, `mcache`, `seen` ring, mesh/fanout, heartbeat |
| [src/api.clvr](src/api.clvr) | Unified C11 / Wasm sans-I/O API | Strict C and zero-import Wasm builds |
| [src/laws.clvr](src/laws.clvr) | Formal kernel & Lean laws | `39/39` `lp_*` laws proven |

## Calling the C and Wasm API

Regenerate bindings and reinitialize state when upgrading from `55e413d`. The state layouts and QUIC signatures changed. State flags and ABI flag arguments use bytes. Pass 0 for false and 1 for true. Each writable region, including state and out-parameters, must be disjoint from all other arguments. For example, put the Yamux header and payload in a separate destination buffer.

- Use `libp2p_is_error` and `libp2p_error_code` on fallible unsigned results. The high bit signals an `LP_E_*` error. Ping reports `LP_E_AGAIN` with consumed counts on partial input. Table upsert returns outcomes 0–4 (self, inserted, updated, evicted, bucket full with an LRU candidate). Bad input and exhausted storage use the common errors. Predicates, scores, comparisons and RTT measurements are plain values.
- Multistream feed returns committed source and output offsets. On a short destination, retry from the returned partial cursor or reuse the entry cursors on `LP_E_SPACE`. Keep incomplete input per stream. Negotiate `/yamux/1.0.0` through multistream-select for registry-based peers.
- Yamux retains both GoAway reasons. Either direction stops new local openings. Crossed remote SYNs can still arrive. Parity and duplicate checks cover active IDs. The bounded session keeps no retirement history, so callers requiring lifetime uniqueness must track retired remote IDs. Local resets reject zero and return `LP_E_CLOSED` for absent streams. Late inbound resets are benign.
- Kademlia lookup returns peer slots in distance order. Read IDs with `libp2p_kad_lookup_peer`. Slots stay pinned while outstanding. Complete each once with `on_reply` or `on_failure` before reusing the lookup. Use `closest_replied` for the final results.
- GossipSub IWANT actions carry a normalized cache key in `msgId` and the original wire ID as a packed span in `wireId`. Encode the request from the latter using the same RPC source. Drain the outbox before replacing that source. History is clamped to 1–5 ticks. Lazy gossip samples up to the larger of D_lazy and one quarter of eligible peers, rounded up.
- QUIC initialization takes the outgoing destination CID, local source CID and original client destination CID. Clients initially pass the same destination twice. Adopt the peer-selected CID with `libp2p_quic_adopt_peer_cid`. Apply the authenticated initial bidirectional limit with `libp2p_quic_grant_bidi` (default zero). Incoming MAX_STREAMS raises cumulative credit. Retire a local slot when both halves close. On receive failure discard output scratch contents. The encrypted packet and transport state remain reusable for a larger-buffer retry.
- Certificate generation takes issuance time in Unix seconds and a positive lifetime in seconds through year 9999. The caller supplies clock and validity policy. Certificate verification checks signatures and identity binding. `quicTlsVerifyAndInitClient` initializes a pinned client for subsequent handshake processing.

## Verification receipts

These results apply to code revision `db9db9c80bc1f7fa5a749f425453d2bccf0896d5`. Both Clever 0.3.0 builds (ready `b132e0f9` and monorepo IR `208191b8`) passed `check` for the API, tests and benchmarks, plus strict C and both strict Wasm builds. Node instantiated all four modules with 104 exports each (101 API functions, memory and two globals), zero imports, and exercised Yamux opening and the Kademlia lookup lifecycle.

The following checks used the ready build.

- `clever prove` reported 5/5 varint and error laws and 39/39 protocol laws proven by the Clever kernel. The run reused cached proof keys.
- `clever secrets src/noise_xx.clvr` reported no secret-dependent branches, addresses or traps in reference semantics. The single local declassification at `noiseDh` matches `tests/declassify.expect`. Dependency declassifications are included separately in the tool output. This analysis provides no machine-code timing guarantee.
- Apple clang 21.0.0 with ASan and UBSan reported `UNIT_TESTS_PASS passed=178 failed=0`. The same binary passed both live transport tests below.
- Both TCP directions passed Noise XX, Yamux, Identify, Ping, GossipSub and Kademlia. The Clever client required `hello-from-rust-server`, `pong:from-clever` and GET_VALUE for `clever-test-key` returning `rust-libp2p-value`. The reverse direction exchanged `hello-from-clever-server` and `ping:from-rust` and returned one FIND_NODE peer. The markers were `INTEROP_CLIENT_PASS`, `DIAL_INTEROP_PASS` and `INTEROP_SERVER_PASS`.

<details>
<summary>SHA-256 of verification artifacts</summary>

| Artifact | SHA-256 |
|---|---|
| C, both builds | `c8eff39ecb61b1db2d5d8cb28f7276a082bea24f4a68cafb20e62ab866570c81` |
| Direct Wasm, both builds | `af09f8e0aed4aa9e341c0f9c686c860fed80e511119f0cedab2c0b08d708b0ca` |
| Via-C Wasm, ready | `2339e0691c33a0af0bad9cc2a369bef222298c0cf7f4b33326fe05e5527a6bd1` |
| Via-C Wasm, monorepo IR | `e7188f9d2fbdf5c528e1b494b0b557742513e281a856a84dcf3869c64a30260e` |
| Varint proof JSON | `6aec8894092347511628acb83609d7264c5951260f681fde09504b1c66707786` |
| Protocol proof JSON | `53cebaf8570e1b109c6f192de17e1062aae215f908a26aa82ae20a62641dd40e` |
| Noise analysis output | `758319a70d8d6cbd61722376cc4b2aece61c8421690dd36d94183c5a6aa41d89` |
| Sanitized test executable | `8cea7985c155ba6390a2ef4da57b56f8af7255f934a3faea8e5ec575693c0734` |
| Rust peer, rustc 1.100.1 release | `7f026e2d038058362f57644eb13bb51e365a1689db708cad72dfd5c953009907` |

</details>

## Live transport tests

Both commands run two Clever endpoints in one process on ephemeral IPv4 loopback ports. They return nonzero on failure. The `unit` mode exercises the same Yamux scheduler with fragmented buffers and the QUIC packet exchange without opening sockets.

- **`yamux-duplex-tcp`** passed with four bidirectional streams and 2,097,152 verified bytes each way. Each peer opens two streams. Both peers exhaust stream 1’s 256 KiB credit, keep stream 2 moving to 320 KiB, exchange Ping and ACK, reset an extra stream, resume on WindowUpdate and finish all four streams. The nonblocking driver checks the ten-second deadline after each pump pair, including the final pair. This tests per-stream flow control over TCP.
- **`interop-quic-loopback`** passed with two live UDP sockets. Temporary send and receive failures share a two-second monotonic deadline per datagram. [The test adapter](tests/quic_loopback.clvr) carries TLS 1.3 messages directly in QUIC CRYPTO frames. It uses 1,200-byte Initial packets, X25519, the TLS package’s transcript and key schedule, protected Handshake packets, ALPN `libp2p` and QUIC transport parameters. Each side checks the other’s self-signed certificate, Ed25519 identity binding (OID `1.3.6.1.4.1.53594.1.1`), CertificateVerify and Finished. After HANDSHAKE_DONE the client sends 1,024 random bytes on bidirectional stream 0. The server echoes the received bytes under 1-RTT protection. Both halves send FIN.

**Rust QUIC dialing remains unverified.** The TLS package’s connection API handles TLS records. The test adapter uses a fixed raw-handshake encoding and a single ordered, lossless packet schedule. Direct Rust interoperability still needs general TLS extension, certificate and transport-parameter negotiation, peer-selected connection IDs, CRYPTO reassembly across coalesced or reordered packets, and loss recovery. Separate unit cases check CID lengths, two reordered CRYPTO fragments, packet-number spaces and authenticated credit updates. The Rust interop results above cover TCP.

## Reproducing Build, Tests, Gates & Benchmarks

```sh
mkdir -p out dist
clever check src/api.clvr
clever check tests/test_libp2p.clvr
clever check bench/bench_libp2p.clvr

# Use the ready build for strict C11 and zero-import Wasm
CLEVER_TV=strict clever c --require-noabort src/api.clvr -o dist/clever_libp2p.c
CLEVER_TV=strict clever wasm --require-noabort --via-c src/api.clvr -o dist/clever_libp2p.wasm
CLEVER_TV=strict clever wasm --require-noabort --direct src/api.clvr -o dist/clever_libp2p.direct.wasm
clever-gate . --c dist/clever_libp2p.c --wasm dist/clever_libp2p.wasm --wasm dist/clever_libp2p.direct.wasm --check-obj

# Formal proofs & secret-flow check
clever prove src/varint.clvr
clever prove src/laws.clvr
clever secrets src/noise_xx.clvr

# Unit + adversarial DoS tests (including ASan + UBSan)
clever c tests/test_libp2p.clvr --exe --keep-c -o out/test_libp2p
clang -O1 -fsanitize=address,undefined -fno-omit-frame-pointer out/test_libp2p.c -o out/test_libp2p_asan
UBSAN_OPTIONS=halt_on_error=1 ./out/test_libp2p_asan unit

# Live Clever-to-Clever TCP and UDP tests
./out/test_libp2p_asan yamux-duplex-tcp
./out/test_libp2p_asan interop-quic-loopback

# Live bidirectional TCP interop vs rust-libp2p 0.57.1
(cd interop/rust-libp2p && cargo build --release --locked)

# Direction A: clever-libp2p -> rust-libp2p
./interop/rust-libp2p/target/release/rust-libp2p-interop serve --seed 1 --publish-on-sub hello-from-rust-server --ready-file /tmp/r.txt &
./out/test_libp2p interop-client <TCP_PORT> <PEER_ID>

# Direction B: rust-libp2p -> clever-libp2p
./out/test_libp2p interop-server 0 out/clv_ready.txt &
./interop/rust-libp2p/target/release/rust-libp2p-interop dial --addr /ip4/127.0.0.1/tcp/<CLV_PORT> --seed 2 --publish ping:from-rust --kad-find --expect-identify --expect-ping --expect-gossip

# Benchmarks (see BENCHMARKS.md for full M5 Max table)
clever c bench/bench_libp2p.clvr --exe --keep-c -o out/bench_libp2p
clang -O3 -mcpu=native -DNDEBUG out/bench_libp2p.c -o out/bench_libp2p_native
./out/bench_libp2p_native --row all --rounds 11
```
