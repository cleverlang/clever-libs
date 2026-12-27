# clever-quic

A bounded connection engine for QUIC v1 (RFC 9000, 9001, 9002) and HTTP/3 (RFC 9114, with RFC 9204's QPACK) in
Clever. It runs sans I/O with caller-owned state, multiplexed streams, flow control, recovery,
HTTP/3 frames and static or dynamic header compression. One C file with a plain C ABI, or one WebAssembly module with no imports.

- **Cannot trap.** All 70 exports are `@noabort(strict)`: the compiler checks, on every build, that no
  Clever input makes them trap or allocate. `out/dist/clever_quic.c` has no trap or abort
  call and no heap call; `out/dist/clever_quic.wasm` has 0 `unreachable` and 0 imports. No `unsafe`.
- **155 laws proven** by Clever's kernel: varints are a bijection, packet numbers reconstruct through
  every wraparound, header protection undoes itself, nonces never repeat, ACK ranges never underflow,
  QPACK integers round-trip, and more. [docs/DESIGN.md](docs/DESIGN.md) says what they do not cover.
- **Secrets are typed.** Keys, keystreams and tags are `Secret<..>`, kept out of branches and indexes
  by the compiler, the AES and carry-less multiply instructions included. Functions that declassify are
  listed in `tests/declassify.expect`.
- **AES on the AES instructions.** AES-128-GCM uses AESE/AESMC and PMULL on Arm (AES-NI and PCLMULQDQ
  on x86) through the compiler's intrinsics; without them, and in wasm, the same calls run a
  constant-time bitsliced circuit.
- **Byte-exact.** RFC 9001 Appendix A, every value, read from the RFC's text; OpenSSL on random packets.
- **Interoperates** with Cloudflare quiche 0.30.1: packets, frames, QPACK and recovery compared layer by
  layer, live connections opened and rebuilt byte for byte, our packets read by its server.

TLS runs in the host. The engine exchanges CRYPTO bytes and uses installed traffic secrets for
packet protection in all three spaces. It supports AES-128-GCM and ChaCha20-Poly1305.

## Driving a connection

All sizes passed with word slices count elements. Byte buffers count bytes. Keep mutable arguments
disjoint, use valid pointers even for zero lengths, and treat state as opaque. The native and Wasm
ABIs have the same argument order. See [the generated header](include/clever_quic.h) and
[the executable example](tests/c/engine.c) for complete calls.

| Per endpoint | Caller storage |
|---|---|
| Connection | `quic_conn_size()` = 29,000 words of 64 bits |
| Secret schedules | 2,496 words of 64 bits, six contexts of 416 words, TX then RX per level |
| Packet workspace | 1,200 bytes for sending, at least the largest plaintext payload for receiving |
| Dynamic QPACK | `quic_qpack_size()` = 1,024 words of 64 bits per direction, plus 4,096 scratch bytes for inserts |

1. Call `quic_conn_init` with role 0 for a client or 1 for a server, local and remote CIDs,
   and six receive limits in transport parameter order (IDs 4–9). These are MAX_DATA,
   MAX_STREAM_DATA bidi local, bidi remote and uni, then MAX_STREAMS bidi and uni.
   Each stream window can be at most 4,096 bytes. Each of the four stream classes has eight slots.
   A server choosing a new local CID calls `quic_conn_original_dcid` with the client's first
   destination CID. A client must initialize with at least eight bytes of original destination CID.
   It learns the server's source CID from the first authenticated, token-free server Initial.
2. Use `quic_tp_encode` for the six limits, then `quic_tp_append` for CID parameters and other
   raw values. Pass this block to TLS. `quic_tp_next` reads a single TLV into ID, offset, length.
   `quic_tp_decode` checks the block (up to 64 parameters, no duplicate IDs) and returns the six
   limits plus ACK delay exponent and max ACK delay in ms. Missing limits default to zero.
   The host validates role-specific parameters, required CIDs and extensions. Apply the authenticated
   peer block once with `quic_conn_peer_params` before using application streams.
3. Derive both Initial secrets with `quic_initial_secrets` on the original destination CID.
   Install each direction using `quic_conn_provide_secret` (level 0 Initial, 1 Handshake, 2 1-RTT,
   RX flag 0 send or 1 receive, algorithm 1 AES-128-GCM or 2 ChaCha20-Poly1305).
   Initial always uses AES. Use the client's secret for client TX and server RX, and vice versa.
   Supply the later traffic secrets from TLS. Read contiguous bytes with `quic_conn_take_crypto`
   and queue TLS output with `quic_conn_feed_crypto` at each level. Retry unaccepted suffixes.
   Call `quic_conn_confirm` on handshake confirmation (the server queues HANDSHAKE_DONE) and
   `quic_conn_discard` for obsolete Initial and Handshake keys at the RFC 9001 milestones.
4. Call `quic_conn_recv` on a mutable datagram, advancing by its returned wire length for
   coalesced packets. On success the header is unmasked in place. Drop authentication failures.
   Poll `quic_conn_send` per installed level until it returns zero, with at least 1,200 output bytes.
   Each successful call produces one protected packet. Send Initial packets as 1,200-byte datagrams.
   Supply positive monotonic times in nanoseconds below 2^62. Arm the host timer at the absolute
   `quic_conn_timer` deadline (zero disables it). On expiry call `quic_conn_timeout` and poll
   again, starting with the returned level. The host handles pacing and anti-amplification.
   Reserve the datagram budget before polling, including 1,200 bytes for a PATH_RESPONSE.
   Send it on the same path that delivered the challenge. The scheduler ignores ACK_ECN
   counters because it does not mark packets or validate feedback.
5. `quic_conn_open` returns the next local stream ID (uni flag 0 or 1).
   `quic_conn_status` writes the close code and four next stream ordinals by ID modulo four.
   `quic_conn_stream_info` reports TX and RX offsets, final size plus one, reset and stop codes
   plus one, TX state (0 open, 1 FIN, 2 reset), available flow credit and contiguous bytes ready.
   `quic_conn_write` accepts up to 960 bytes per call and commits FIN only on a fully accepted
   write. Zero means blocked for nonempty input. An empty FIN succeeds with zero. E_SPACE
   indicates exhausted slots. Poll sends and process ACKs before retrying.
   `quic_conn_read` returns ordered bytes and writes a status (0 open, 1 EOF, 2 reset),
   the reset code and the peer's STOP_SENDING code plus one. Reading queues credit.
   Receive limits increase only when the matching MAX frame is sent.
   Consume terminal indications even for empty streams to release slots.
   `quic_conn_stop` asks the peer to reset. `quic_conn_reset` abandons the send half.
6. Call `quic_conn_close` and poll the desired level for a transport CONNECTION_CLOSE.
   `quic_conn_status` returns 0 open, 1 close queued, 2 close sent or 3 peer closed.
   For a local protocol error, the status code is the transport error sent on the wire.
   The receive call separately returns an ABI error. The host manages close retransmission
   policy and draining time. Erase keys and application buffers when finished.

### HTTP/3 and QPACK

Keep using `quic_qpack_encode` and `quic_qpack_decode` for the default capacity of zero.
For dynamic compression initialize the local encoder with `quic_qpack_init` using the peer's
SETTINGS_QPACK_MAX_TABLE_CAPACITY, sender 1 and SETTINGS_QPACK_BLOCKED_STREAMS. Initialize the
decoder with the local settings and sender 0. Both settings default to zero. The maximum supported
capacity is 4,096 bytes. Current capacity starts at zero until a capacity instruction arrives.

`quic_qpack_instruction` writes one instruction. Operations 0–4 are capacity, literal insert,
static-name insert, dynamic-name insert and duplicate. The integer argument is the capacity or
index (dynamic indices relative to the current insertion count). Apply the resulting bytes with
`quic_qpack_encoder` to the sending table before sending them on the HTTP/3 encoder stream.
Apply incoming instructions to the receiving table with the same function. Operations 5–7 are
section acknowledgment, cancellation and insert count increment. Send these on the decoder stream
and process them on the sending table with `quic_qpack_decoder`. Each reader consumes one complete
instruction and returns its length. Buffer fragmented instructions in the host.

`quic_qpack_dyn_encode` takes a stream ID, Base, ordinary four-word field descriptors, and one
absolute insertion index per field (first index 0, UINT64_MAX for static or literal).
It chooses relative or post-base references, falling back to name-only references for different
values or never-indexed fields. Prepend a HEADERS frame header with `quic_h3_header`.
`quic_qpack_dyn_decode` writes the same fields as the static decoder plus Required Insert Count
in used[2]. Acknowledge a successful section with nonzero count. Error byte 0x17 means blocked.
With a zero blocked-stream limit the decoder rejects a future count as a decompression failure.
For a positive limit the decoder has no stream ID. The host must track the set of stream IDs
with blocked sections. If adding a new ID would exceed SETTINGS_QPACK_BLOCKED_STREAMS,
close with QPACK_DECOMPRESSION_FAILED (0x200). Otherwise retain the section and retry
after insertion. Remove the ID once no section on that stream remains blocked or on cancellation.
For the control stream's first frame, decoder error byte 0x18 maps to H3_MISSING_SETTINGS.
Duplicate SETTINGS identifiers produce error byte 0x12 on encode and decode.
The host owns HTTP/3 stream types, control stream sequencing, blocked-section storage, field
semantics and message lifecycle. See `http3()` in the test client for a request over real streams.

### Limits

This single-path profile has 48 shared reliable frame slots, a dedicated HANDSHAKE_DONE
slot and 64 recovery slots per space. It sends up to 32 ACK ranges and validates every
incoming range, retaining the largest and those covering tracked packets. It queues up to
128 PATH_RESPONSE values and drops excess challenges. It emits one frame per packet
plus padding for Initial packets and path responses. Each CRYPTO level and stream has a
4,096-byte receive window. Drain it promptly.
Slots retire in ordinal order within a class. Dynamic QPACK tracks 32 outstanding sections
and may conservatively refuse an insertion or a blocked section. The host supplies TLS 1.3,
certificate validation, timers, address validation, socket I/O and connection routing. There is
no integrated 0-RTT, Retry, migration, CID rotation or 1-RTT key update state machine.
Use the lower-level primitives where appropriate. No production readiness or audit is claimed.

## Lower-level primitives

```c
#include "clever_quic.h"                                        /* include/; link what tools/ffi/ship.py builds */

uint64_t tx[416], rx[416], h[12], res[4];                       /* key contexts: secret */
uint8_t cs[32], ss[32];
quic_initial_secrets(cs, ss, dcid, dcid_len);                   /* a client's first packet */
quic_keys_install(rx, 1, cs);                                   /* 1 AES-128-GCM, 2 ChaCha20 */

quic_header_parse(pkt, n, my_cid_len, h);                       /* h[0] type, h[8] packet number, h[10] end */
uint64_t len = quic_unprotect(rx, 1, out, cap, pkt, h[10], h[8], largest, res);
uint64_t k = quic_frames_decode(out, len, h[0], records, 8 * 64, ranges, 256, stop);

uint64_t hl = quic_short_header(hdr, 64, cid, cid_len, 0, 0, pn, quic_pn_len(pn, acked));
len = quic_protect(tx, alg, pkt, cap, hdr, hl, pn, frames, frames_len);

quic_rec_sent(st, words, 2, pn, len, 3, now);                   /* 2: application data; 3: ack-eliciting, in flight */
quic_rec_ack(st, words, 2, ranges, nr, 0, n, delay, 0, now, acked, cap, lost, cap, res);

quic_h3_headers(out, cap, 0, text, text_len, fields, 4 * n, n); /* HEADERS with its field section */
quic_qpack_decode(section, len, out, cap, fields, nf, 1, used);
```

A result at or above 2^64 - 256 is an error (`src/layout.clvr`). Outputs must not overlap inputs. The
comments at each function in `src/` are the reference.

## Numbers

The last of three historical runs of the primitive benchmarks (all kept) on an Apple M5 Max, one core, 15 alternating
rounds, 27 rows: **50 wins, 1 tie, 1 loss** (25/1/1 against quiche, 25/0/0 against ngtcp2 and nghttp3).
The other two runs: 50/0/2 and 47/0/5, differing only in ChaCha20-Poly1305 rows whose ratios to quiche
sit near 1. AES-128-GCM and Initial packets, which lost by 3 to 11 times with bitsliced AES (2026-11-25),
win every row in all three runs now that the compiler has AES and PMULL intrinsics. Decoding 1000
varints loses to quiche in all three.

| | clever-quic | quiche | ngtcp2 / nghttp3 |
|---|---:|---:|---:|
| Initial: decrypt + frames, 1200 B | **0.17 us** | 0.52 us | 0.35 us |
| 1-RTT ChaCha20-Poly1305 protect + unprotect, 1200 B | **1.46 us** | 1.57 us | 1.83 us |
| 1-RTT AES-128-GCM protect + unprotect, 1200 B | **0.27 us** | 0.32 us | 0.41 us |
| parse STREAM + ACK (16 ranges) + CRYPTO | **25 ns** | 411 ns | 70 ns |
| decode 1000 varints | 1.30 us | **1.09 us** | 1.88 us |
| decode a browser's HEADERS | **0.72 us** | 1.49 us | 1.28 us |
| recovery: 16 sent, one ACK, one loss | **104 ns** | 723 ns | n/a |

The layers do not all do equal work (quiche copies and allocates where this leaves data in place; its
recovery keeps more). [BENCHMARKS.md](BENCHMARKS.md) has every row, the method and the caveats; the raw
log is in `bench/results/`.

## Build and test

```sh
tests/run.sh            # the gate (tests/run.sh --full: all of it)
tools/dist.sh           # include/, and C and Wasm in out/dist/, from src/
bench/run.sh            # the benchmark, then BENCHMARKS.md
```

Needs `clever` with the AES intrinsics (cleverlang of 2026-11-25 or later; `CLEVER_BIN`, or a checkout
beside this one), clang, node, python3, wabt, cargo, cmake and OpenSSL 3. References and crates are
fetched into `out/`, pinned by hash, never into `$HOME`.

The gate also compiles the connection test client with ASan/UBSan and with a wasm32-enabled
Clang (`WASM_CC`, default Homebrew LLVM) and wasm-ld. Both clients exercise the same assertions
against the generated libraries. The quiche comparison still tests the underlying primitives.
The connection test uses a deterministic TLS test peer and real packet protection.
