# Design

## What it is

The QUIC v1 engine consumes and produces packets without socket I/O. The host drives the clock
and TLS, supplies traffic secrets, and owns all buffers. The HTTP/3 frame and QPACK codecs operate
on ordered stream bytes. See the [connection guide](../README.md#driving-a-connection) for the ABI
and the limits of the single-path profile.

| File | What |
|---|---|
| `src/varint.clvr` | variable-length integers (RFC 9000 §16) |
| `src/packet.clvr` | long and short headers, whole Retry and Version Negotiation packets; the Retry tag |
| `src/header_prot.clvr` | packet numbers, header protection, packet protection |
| `src/keys.clvr`, `sha256.clvr` | Initial secrets, keys of a traffic secret, key updates; HKDF-SHA256 |
| `src/aes.clvr`, `gcm.clvr` | AES-128 on the AES instructions, GCM |
| `src/chacha20poly1305.clvr` | ChaCha20-Poly1305, the ChaCha20 mask |
| `src/frame.clvr` | every frame of RFC 9000, 0x00 to 0x1e, decoded and encoded |
| `src/conn.clvr` | packet spaces, TLS hooks, transport parameters, streams and flow control |
| `src/qpack_dyn.clvr` | dynamic field references, instruction streams and eviction |
| `src/recovery.clvr` | RFC 9002 with NewReno or CUBIC (RFC 9438); received packet number ranges |
| `src/h3_qpack.clvr`, `qpack_tables.clvr`, `huffman.clvr`, `huff_tables.clvr` | HTTP/3 frames; QPACK with the static table |
| `src/api.clvr`, `layout.clvr` | the 70 exports; error codes and the key context |
| `src/laws.clvr`, `huff_laws.clvr` | the laws |

Where code comes from: ChaCha20-Poly1305 is adapted from clever-wg (cleverlang's `lib/crypto`); the
Huffman tables, decoder and their laws, and the prefix-integer word functions, from clever-http; the
SHA-256 block function and the shape of the AES key schedule from `lib/crypto`. Each file says what
changed.

## Packets

`headerParse` reads a header without keys. It checks what RFC 8999 and RFC 9000 §17 let a receiver
check there (fixed bit, connection ID lengths and declared lengths) and gives the packet end
for splitting coalesced packets. For protected long headers it also checks room for a sample.
For short headers the sample check happens in `unprotect`.

`protect` takes a clear header that ends with its packet number, and the payload. `unprotect` removes
header protection in place, reconstructs the packet number (RFC 9000 A.3), opens the payload into
another buffer, and only then looks at the reserved bits. An authenticated reserved-bit error
restores the protected header and makes the connection queue a protocol violation close.
On authentication failure it restores header protection and clears the plaintext output.
A caller with two key generations tries each context with the same header protection key.

Two ciphers: AEAD_AES_128_GCM and AEAD_CHACHA20_POLY1305. AES-256-GCM (SHA-384) and AES-128-CCM are
not here. RFC 9001 §6.6's limits on packets per key are the caller's to count.

## AES

AES uses the compiler's AES intrinsics (`aesEncRound`, `aesEncLastRound`, their four-block forms,
`aesSubWord`; cleverlang's `Clever/Prelude/hw.clvr`). In the C file each is AESE and AESMC on Arm, or
AESENC on x86 with AES-NI, and the round key is folded into the next AESE. Where the target has no AES
instruction (`-DCLEVER_NO_HW`, a CPU without the feature, wasm) the same call runs the intrinsic's
reference body: a constant-time bitsliced S-box circuit (Boyar and Peralta), with no table and no branch.
GHASH is `clmulLo` and `clmulHi` (PMULL and PMULL2, or PCLMULQDQ), eight blocks per reduction, and
GCM is stitched: each batch of eight counter blocks is encrypted and then hashed in the same loop
iteration, so the AES rounds of one batch and the carry-less products of the one before overlap. The
gate builds both ways: the vectors run against OpenSSL with the instructions and with
`-DCLEVER_NO_HW`, and the object of the first must hold `aese` and `pmull`, the second neither.

Before 2026-11-26 the compiler had no AES intrinsic and AES here was bitsliced software, about
0.9 GB/s on an M5 Max; with the instructions a 1200-byte packet protects and unprotects in 0.27 us,
against 0.32 us for quiche's BoringSSL and 0.41 us for ngtcp2's OpenSSL (BENCHMARKS.md). That an instruction computes its reference body is the compiler's
assumption, tested by cleverlang's `tests/hw` (the Arm build, the no-instruction build and an x86-64
build against a model, 10,000 inputs per intrinsic) and listed by `clever trust`.

## Secrets

Keys, IVs, traffic secrets, key schedules, GHASH keys, the keystream, HMAC states and expected tags
are `Secret<..>`: the compiler refuses a branch, an index, a division or a trap that depends on one.
Values become public only at `declassify`, in the functions `tests/declassify.expect` lists (the gate
compares): ciphertext and plaintext bytes at the XOR, tags that are sent, the header protection mask,
and one-bit tag verdicts.

The hardware intrinsics (AES rounds, carry-less multiplication, SHA-256 rounds) take secret operands
and give secret results, so no `declassify` is needed to reach them: the compiler checks every
intrinsic's reference body as constant time with every value secret (SPEC-v1 §8.3). That the
instructions take data-independent time is assumed, as for the multiply and shift instructions.

Not claimed: that clang keeps the property, anything about speculation, or that locals are erased from
the stack. The key context is the caller's to erase.

## Frames

A decoded frame is 8 words; data stays where it is and ACK ranges go to a caller's array. Decoding
refuses what the RFC calls malformed: ranges below zero, stream and crypto data past 2^62 - 1, an
empty NEW_TOKEN, stream counts above 2^60, NEW_CONNECTION_ID's lengths and order, a frame type not in
its shortest form, a frame its packet type may not carry, a packet without frames. In 0-RTT packets it
refuses the frames RFC 9000 §12.4 lists as impossible there. DATAGRAM (RFC 9221) is not decoded.

## Recovery

One array of words: a header and, per packet number space, a ring of 24-byte slots. `recSent`
refuses a packet when the ring is full, so a caller bounds what it has outstanding (64 packets in the
Initial and Handshake spaces, a chosen power of two for application data). `recAck` reports the newly
acknowledged and the lost packet numbers; what was in them is the caller's. Times are nanoseconds.

It follows RFC 9002's appendices, with these choices: the packet threshold 3 and time threshold 9/8;
congestion avoidance by RFC 3465 byte counting; persistent congestion over consecutive lost numbers
of one space found lost together (stricter than the RFC allows, never looser); acknowledgment delay
ignored in the Initial space; CUBIC in integers with milliseconds, the Reno-friendly region and fast
convergence. There is no pacing, HyStart++, spurious-loss detection or ECN validation (the caller
passes a CE count only if it trusts it). The integrated scheduler always passes zero.
Recovery slots follow send order. Unpadded ACKs advance the packet number without using
a slot. Padded ACKs count against the congestion window without eliciting acknowledgments.
The ACK API requires descending, non-overlapping ranges separated by at least one packet.
An ACK advancing the largest number drives loss detection even when it covers no tracked packets.

## Connection state

Each of the four stream classes has an ordinal floor and eight slots. A high-water mark charges
the aggregate receive window for gaps just once. FIN and RESET establish a final size. Each
receive ring has a presence bitmap so a conflicting buffered overlap fails and only contiguous
bytes reach the caller. Reading replenishes pending credit with saturation at the varint ceiling.
Only a successful send advances the corresponding advertised receive limit. Retire
completed streams in order after delivery and send acknowledgments, then advertise new limits.

The first 640 state words hold recovery. A separate queue retains frame contents until ACK.
Each recovery slot has a side record with its packet number, frame slot and slot generation.
A probe creates another record for the same generation. Any matching ACK completes the frame.
Loss makes it ready again when the last outstanding copy is lost. Full recovery storage applies
backpressure without declaring loss. The three CRYPTO levels share reassembly logic but have
independent offsets, keys and packet numbers. TLS runs outside the packet engine. The host
installs directional secrets and discards old levels.

## HTTP/3 and QPACK

The default static decoder rejects nonzero Required Insert Count and dynamic references.
Opt-in dynamic tables use a descriptor ring and a byte ring. Capacity accounts for decoded
name and value lengths plus 32 bytes per entry. Stage the new entry before evicting its source.
The sender pins entries awaiting feedback and keeps outstanding sections in stream order.
The decoder reconstructs Required Insert Count modulo twice the SETTINGS maximum entry count,
validates Base before reporting blocking and checks the largest reference against the declared
count on success. For positive blocked-stream limits the host counts distinct blocked decoder
streams as described in the README. The encoder counts distinct IDs in its section queue.

The decoder optionally checks every field as RFC 9114 §4.2 says; pseudo-header rules
across a message are the caller's. `h3Decode` enforces which frame may come on which stream, SETTINGS
first and once, reserved HTTP/2 types and settings, exact lengths.

## What is checked, and by what

| Claim | By |
|---|---|
| 155 laws | Clever's kernel: bit-blasting with LRAT certificates, or evaluation of closed claims |
| no input traps any export | `@noabort(strict)` on all 70, by the compiler's checks engine under `CLEVER_TV=strict`; the C and wasm backends are tested, not proven |
| no trap in what is shipped | the gate counts trap tokens in the C, trap instructions in its object, `unreachable` and imports in the wasm: 0 of each |
| the packets are RFC 9001's | Appendix A, every value, read from the RFC's text; OpenSSL on random packets |
| the RFCs' rules | `tests/c/rules.c`, inputs written by hand |
| connection and dynamic QPACK | `tests/c/engine.c`, native sanitizers and the distributed Wasm module |
| recovery | `tests/c/recovery.c` (RFC 9002 and 9438 in floating point); quiche on random traces |
| interoperation | `tests/c/interop.c`: quiche 0.30.1, layer by layer and live |
| memory safety of the C | ASan and UBSan, every buffer an exact heap block |
| wasm equals native | the fuzzer's cases, outcome by outcome |
| the tests notice | `tests/mutants.sh`: 42 planted bugs |

The laws:

- **Varints**: the shortest length is minimal and fits; decoding any encoding of sufficient length gives
  the value and the length whatever bytes follow; re-encoding in the same length gives the bytes back;
  shortest encodings are distinct.
- **Packet numbers**: for every largest processed number and every number in the window around the next
  one, `decodePn` of the truncated number is that number, at each of the 4 lengths; the result is always
  congruent to what was sent; a length chosen by `pnBytes` decodes at every receiver that may hold
  anything from the acknowledged number up; that length is the least.
- **Header protection**: applying a mask twice is the identity, on the first byte and on the packet
  number; unprotecting, which learns the packet number's length from the byte it has just uncovered,
  undoes protecting; form bits and the bytes after the packet number do not change.
- **Nonces**: two packet numbers never share one under an IV.
- **Connection and dynamic QPACK** cover stream direction, offset and credit arithmetic, distinct
  ring slots, eviction bounds and relative indexing. These word laws do not establish correctness
  of the complete state machines, scheduling, TLS integration or generated machine code.
- **ACK ranges**: an accepted range lies below the one before, at least one number apart, with nothing
  underflowed; exactly the ranges that would pass zero are refused; what is encoded decodes. For the
  receiver's set: growing and joining ranges add exactly the new number.
- **Frames, HTTP/3**: the packed tables are RFC 9000's table 3 and RFC 9110's tchar; SETTINGS first and
  once; reserved types never.
- **Recovery**: RTT smoothing stays between its inputs (less 2 ns of rounding), the loss delay and PTO
  respect their floors. Deadline addition and backoff saturate. The `isLost` predicate is
  monotone and cannot declare loss before either threshold is met. This law covers the
  predicate alone. Scheduler behavior under storage pressure is exercised by the engine tests.
- **AES**: `aesSubWord`, the key schedule's SubWord, is FIPS 197's S-box on every byte (by evaluation
  of the intrinsic's reference body, all 256 values in mixed lanes); the key schedule's Rcon recurrence
  gives FIPS 197's ten constants. The kernel evaluates the reference body: that AESE computes the same
  is the compiler's tested assumption. **GCM**: different 32-bit counters give different counter
  blocks, so no key stream block repeats within a packet.
- **QPACK**: prefix integers, for prefixes of 3, 4, 6, 7 and 8 bits and every value below 2^32, both ways,
  whatever bits and bytes surround them; every static entry is found by its name and value. **Huffman**: the
  code is canonical, complete and prefix-free, and every decode table entry agrees with it.

They are about arithmetic and decisions. They are not a proof that AES, GHASH, ChaCha20 or SHA-256 compute
their standards, of the vector code (the kernel does not translate vectors), of the byte loops that join
the word functions, or of any security property of QUIC. Prefix integers from 2^32 to 2^62 are tested.

## Interop

`tests/c/interop.c` runs quiche 0.30.1 in the same process: packets of every type protected by each and
opened by the other, byte for byte; frames parsed and written by both; QPACK sections byte for byte, but
that a static entry with an empty value is sent here as one index where quiche sends a name reference
and an empty string; recovery traces with equal RTT state, losses, bytes in flight and timers, and
windows equal outside congestion avoidance, where the two count acknowledged bytes from different starts
(at most two datagrams apart). Live: a quiche client and server handshake and exchange an HTTP/3
request; with their logged secrets every packet they sent is opened, its frames parsed and the packet
rebuilt byte for byte, and packets made here (an HTTP/3 request with an ACK, stream data) are delivered
to the quiche server, which reads them and drops a forged one. The live connections negotiate
AES-128-GCM; ChaCha20-Poly1305 is covered packet by packet. ngtcp2 and nghttp3 are cross-checked by the
benchmark before it times anything.

## wasm

`out/dist/clever_quic.wasm` is the LLVM route (SIMD128): 0 imports, 0 `unreachable`. AES, SHA-256 and
carry-less multiplication are their constant-time reference bodies there. The module has a 256 KiB shadow stack; place
buffers at or above `__heap_base`.
