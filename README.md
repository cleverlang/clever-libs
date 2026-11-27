# clever-libp2p

A formally verified, zero-trap, zero-import-Wasm, constant-time **libp2p** transport and protocol stack written in 100% pure CleverLang (`.clvr`), verified live over TCP loopback against **rust-libp2p 0.57.1**.

- **Zero Python and zero Shell** in `src/`, `tests/`, and `bench/` (all tests, adversarial DoS suites, live TCP interop peers, and benchmark runners are pure `.clvr`).
- **Zero `unsafe`**, **zero `extern`** in `src/`, **zero heap allocation** in the core (`dist/clever_libp2p.{c,wasm,direct.wasm}`).
- **90 / 90 core exports `noabort: proven`** under `CLEVER_TV=strict --require-noabort`.
- **14 / 14 M5 Max benchmark wins vs `rust-libp2p 0.57.1`** (`14W / 0T / 0L`, **32.8× lower whole-suite Peak RSS** — see [BENCHMARKS.md](BENCHMARKS.md)).

## Implemented Stack (`src/`)

| Module | Scope | Key Properties |
|---|---|---|
| [src/varint.clvr](src/varint.clvr) | Canonical unsigned LEB128 varints + length-prefixed framing | `<= 63` bits, `<= 9` bytes, rejects overlong & length bombs (`5/5` kernel laws proven) |
| [src/peer_id.clvr](src/peer_id.clvr) | Ed25519 `PeerId`, `crypto.pb.PublicKey`, Base58btc | Identity multihash (`0x00 0x24 ...`), radix-`58^5` + LUT codec, byte-exact with `rust-libp2p` |
| [src/multiaddr.clvr](src/multiaddr.clvr) | Text & binary `multiaddr` codec | Single-pass `/ip4`, `/ip6` (RFC 5952), `/dns{,4,6}`, `/tcp`, `/udp`, `/quic-v1`, `/p2p`, `/tls`, `/noise`, `/yamux` |
| [src/multistream.clvr](src/multistream.clvr) | `multistream-select 1.0.0` | Interactive & optimistic dialer/listener, `/na`, `ls`, exact byte consumption |
| [src/noise_xx.clvr](src/noise_xx.clvr) | `Noise_XX_25519_ChaChaPoly_SHA256` | Rev 34 handshake + libp2p Ed25519 identity payload + `Secret<U8>` keys |
| [src/yamux.clvr](src/yamux.clvr) | Yamux v1.0.0 stream multiplexer | `Data`, `WindowUpdate`, `Ping`, `GoAway`, flow-control & parity enforcement |
| [src/quic_transport.clvr](src/quic_transport.clvr) | libp2p QUIC-v1 (`/quic-v1`) | Built on `clever-quic` + `clever-tls13` + X.509 OID `1.3.6.1.4.1.53594.1.1` |
| [src/identify.clvr](src/identify.clvr) | `/ipfs/id/1.0.0` | Full Protobuf codec + varint framing via `clever-proto` |
| [src/ping.clvr](src/ping.clvr) | `/ipfs/ping/1.0.0` | 32-byte echo state machine + RTT tracking |
| [src/kademlia.clvr](src/kademlia.clvr) | `/ipfs/kad/1.0.0` | Protobuf codec, SHA-256 XOR metric, 256 k-buckets (`K=20`), LRU + `alpha=3` lookup |
| [src/scoring.clvr](src/scoring.clvr) | GossipSub v1.1 Peer Scoring | `P1`–`P7` in overflow-safe `10^6` fixed-point `I64` arithmetic + thresholds |
| [src/gossipsub.clvr](src/gossipsub.clvr) | `/meshsub/1.1.0` & `/meshsub/1.2.0` | Full RPC codec incl. v1.2 `IDONTWANT`, `mcache`, `seen` ring, mesh/fanout, heartbeat |
| [src/api.clvr](src/api.clvr) | Unified C11 / Wasm sans-I/O API | `95` Wasm exports (`0` imports, `0` traps) |
| [src/laws.clvr](src/laws.clvr) | Formal kernel & Lean laws | `39/39` `lp_*` laws + `83` prelude `Eq`/`Ord` laws proven |

## Verification Receipts

- **`CLEVER_TV=strict clever c --require-noabort src/api.clvr`** + **`clever-gate --check-obj`**:
  - `dist/clever_libp2p.c`: `12,522,776 B` (`traps=0`, `heap=0`, `obj_traps=0` via `clang -O2 -c` + `objdump -d`)
  - `dist/clever_libp2p.wasm` (`--via-c`): `1,253,793 B` (`imports=0`, `reach_traps=0`, `call_indirect=0`, instantiated in Node.js)
  - `dist/clever_libp2p.direct.wasm` (`--direct`): `4,860,276 B` (`imports=0`, `reach_traps=0`, `call_indirect=0`, instantiated in Node.js)
- **Formal Proofs (`clever prove`)**:
  - `src/varint.clvr`: `5/5` `uvarint_*` / `lp_err_*` kernel laws proven
  - `src/laws.clvr`: `39/39` `lp_*` protocol & transport kernel laws proven (`122` total proven laws in file)
- **Constant-Time Secrets (`clever secrets src/noise_xx.clvr`)**:
  - `noiseHkdf2`, `noiseDh`, `noiseBuildPayload`, `noiseInit`, `encryptAndHash`, `decryptAndHash` keep all private keys, DH shared secrets, chaining keys, and cipher keys in `Secret<U8>` with `0` secret-dependent branches/addresses/traps and `0` unintended declassifies (`declassify: PASS`, matching `tests/declassify.expect`: `noise_xx.clvr noiseDh 1` for RFC 7748 all-zero shared-secret check).
- **Unit + Adversarial DoS Suite (`tests/test_libp2p.clvr`)**:
  - Compiled with `clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer`: **`UNIT_TESTS_PASS passed=136 failed=0`** (overlong varints, 10B varint bombs, 4 GiB frame length bombs, truncated frames, Noise XX bad MAC / tampered msg2 & msg3 / replay nonce / oversized plaintext, Yamux bad parity SYN / 32 MiB window overflow / >64 KiB frame / 64-stream saturation, QUIC X.509 cert tamper, Ping chunked & tampered echo, Kademlia `K=20` bucket saturation & dead-LRU eviction, GossipSub v1.2 `IDONTWANT` suppression & P4 invalid-msg graylist drop & >1 MiB RPC frame bomb).
- **Live Bidirectional TCP Loopback Interop vs `rust-libp2p 0.57.1`** (`interop/rust-libp2p/`):
  - **Direction A (`clever-libp2p` dialing `rust-libp2p`)**: Noise XX auth (`12D3KooWKQtr7wGNcW16b9eGZy3WFchTeo61Z53mippVXE56YjA3`) + Yamux + Identify (`rust-libp2p-interop/0.57.1`, 9 protocols) + Ping (`rtt_us=92`) + GossipSub v1.2 (`hello-from-rust-server` & `pong:from-clever`) + Kademlia `GET_VALUE` (`rust-libp2p-value`) → `INTEROP_CLIENT_PASS` (`rc=0`).
  - **Direction B (`rust-libp2p` dialing `clever-libp2p`)**: Noise XX auth (`12D3KooWM8W4vSXpBP31GhcUfPWTuF6t6YSwvb2sDmA3dzCi7wtP`) + Yamux + Identify (`clever-libp2p/0.1.0`, 4 protocols) + Ping (`rtt_us=163`) + GossipSub v1.2 (`hello-from-clever-server` & `ping:from-rust`) + Kademlia `FIND_NODE` (`peers=1`) → `DIAL_INTEROP_PASS` & `INTEROP_SERVER_PASS` (`rc=0`).
  - Note on `QUIC-v1`: `interop/rust-libp2p` runs a live `QUIC-v1` listener and self-test (`DIAL_INTEROP_PASS`), while `clever-libp2p`'s `src/quic_transport.clvr` sans-I/O packet/X.509 stack is verified in `tests/test_libp2p.clvr`; live UDP `QUIC-v1` loopback between `clever-libp2p` and `rust-libp2p` is not yet wired in the `tests/test_libp2p.clvr` CLI runner (TCP loopback is live-verified in both directions).

## Reproducing Build, Tests, Gates & Benchmarks

```sh
# Typecheck & emit strict-noabort C11 + 0-import Wasm
CLEVER_TV=strict clever c --require-noabort src/api.clvr -o dist/clever_libp2p.c
CLEVER_TV=strict clever wasm --require-noabort --via-c src/api.clvr -o dist/clever_libp2p.wasm
CLEVER_TV=strict clever wasm --require-noabort --direct src/api.clvr -o dist/clever_libp2p.direct.wasm
clever-gate . --c dist/clever_libp2p.c --wasm dist/clever_libp2p.wasm --wasm dist/clever_libp2p.direct.wasm --check-obj

# Formal proofs & secret-flow check
clever prove src/varint.clvr
clever prove src/laws.clvr
clever secrets src/noise_xx.clvr

# Unit + adversarial DoS tests (including ASan + UBSan)
clever c tests/test_libp2p.clvr --exe -o out/test_libp2p
clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer out/test_libp2p.c -o out/test_libp2p_asan
./out/test_libp2p_asan unit

# Live bidirectional TCP interop vs rust-libp2p 0.57.1
(cd interop/rust-libp2p && RUSTFLAGS="-C target-cpu=native" cargo build --release)

# Direction A: clever-libp2p -> rust-libp2p
./interop/rust-libp2p/target/release/rust-libp2p-interop serve --seed 1 --publish-on-sub hello-from-rust-server --ready-file /tmp/r.txt &
./out/test_libp2p interop-client <TCP_PORT> <PEER_ID>

# Direction B: rust-libp2p -> clever-libp2p
./out/test_libp2p interop-server 0 out/clv_ready.txt &
./interop/rust-libp2p/target/release/rust-libp2p-interop dial --addr /ip4/127.0.0.1/tcp/<CLV_PORT> --seed 2 --publish ping:from-rust --kad-find --expect-identify --expect-ping --expect-gossip

# Benchmarks (see BENCHMARKS.md for full M5 Max table)
clever c bench/bench_libp2p.clvr --exe -o out/bench_libp2p
clang -O3 -mcpu=native -DNDEBUG out/bench_libp2p.c -o out/bench_libp2p_native
./out/bench_libp2p_native --row all --rounds 11
```
