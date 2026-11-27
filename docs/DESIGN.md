# Design

## What it is

A sans-I/O WireGuard tunnel to one peer: the handshake `Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s`,
cookies, transport packets, session rotation. Bytes in, bytes out. The host owns the sockets,
the clock, the randomness, the timers, the routing table and the memory.

A tunnel is two fixed buffers: `st` (256 public `U64` words) and `ks` (704 secret bytes).
There is no allocation, no global state and no recursion. Several peers are several tunnels:
`wg_initiation_static` says which peer sent an initiation, and `wg_receiver` which tunnel a
response, cookie reply or transport packet is for.

| File | What |
|---|---|
| `src/blake2s.clvr` | BLAKE2s (RFC 7693), the keyed 16-byte MAC, HMAC-BLAKE2s, KDF1/2/3 |
| `src/x25519.clvr`, `safegcd.clvr` | X25519: Montgomery ladder on 4x64 limbs, Bernstein-Yang inversion |
| `src/edbase.clvr`, `fe51.clvr` | public keys: a fixed-base comb on the Edwards form |
| `src/chacha20poly1305.clvr` | ChaCha20-Poly1305, HChaCha20, XChaCha20-Poly1305 |
| `src/replay.clvr` | the anti-replay window |
| `src/noise.clvr` | messages 1, 2 and 3, mac1/mac2, session keys |
| `src/session.clvr` | the session slots, transport packets, expiry |
| `src/layout.clvr` | the layout of `st` and `ks`, the error codes |
| `src/api.clvr` | the 32 exports |
| `src/laws.clvr` | the laws |

X25519, safegcd, the comb, the radix-2^51 field and the ChaCha20-Poly1305 rounds are adapted
from cleverlang's `lib/crypto` and from clever-tls13; each file says what changed. BLAKE2s's KDF,
XChaCha20, the replay window, the protocol and the sessions are written here.

## The handshake

Whitepaper section 5.4, with these choices:

- **Nothing changes unless everything checks.** A message that fails mac1, an AEAD, the peer's
  key, the timestamp or an index leaves `st` and `ks` byte for byte as they were
  (`tests/c/fuzz.c` compares both after every rejection).
- **mac1 first**, always, before any Diffie-Hellman. Under load the host asks
  `wg_under_load`, which checks mac1 and mac2 and writes the cookie reply in one pass.
- **All-zero DH results are refused**, so a low-order ephemeral or static key never becomes a
  session (the whitepaper leaves it open; wireguard-go and the kernel refuse too).
- **TAI64N both ways.** The responder accepts only timestamps after the greatest it has
  accepted; the initiator refuses to send one that is not after its last, so a clock that
  goes back shows up as an error at home, not as silence from the peer.
- **One handshake at a time.** Accepting the peer's initiation abandons ours, as wireguard-go
  does. If both sides initiate at once and both messages are delivered, both are abandoned and
  the next retry wins; the host's retry jitter does the rest (whitepaper section 6.1).
- **The sender index is not authenticated by the transcript.** That is WireGuard, not this
  implementation: Noise's hash covers the keys and ciphertexts, and the index in bytes 4..8 only
  mac1, which anyone who knows the recipient's public key can compute. An attacker on the path
  can therefore make a handshake establish with a wrong index, which fails to carry traffic (a
  denial of service it has anyway). The fuzzer recomputes mac1 on most of its mutated messages
  for this reason, and its oracle allows exactly that field.

mac1's key block is absorbed once per peer (`b2sMacMid`), and the static-static DH and the two
initial transcript hashes are computed in `wg_init`.

## Sessions

Four slots, at most three live: current, previous, next. The initiator's session is current as
soon as the response checks. The responder's is next, usable for receiving, until the
initiator's first transport packet opens with it, and only then current (the responder cannot
send before the initiator has confirmed). A replaced session's keys and state are zeroed at
once.

`wg_tick` erases: sessions 180 s after they were made (the whitepaper keeps them, unusable, for
540 s), an unanswered handshake after 90 s, a cookie after 120 s; and says when to rekey (120 s
for the initiator, 2^60 messages for either). Sending stops at 2^64 - 2^13 - 1 messages.

Padding is to a multiple of 16 but not past the MTU (as wireguard-go); a received packet may
have any length. `aeadSeal` reads the padding as zeros without copying the payload.

## The replay window

RFC 6479: a ring of 32 words, 2048 bits, cleared a word at a time. One word is always the block
being filled, so the window proper is 1984 counters below the highest. It is written only after
the packet's tag has verified. Counters travel in the clear: nothing in it is secret.

`replayAccept` has four paths (same block, next block, a jump, behind). The meaning is two scalar
functions, `rpFresh` (would c be accepted) and `rpNext` (a ring word afterwards). The laws:

1. **Soundness**, over one arbitrary tracked counter s and any sequence of accepted counters:
   `replay_init` and `replay_step` (an invariant that ties s's bit to "s was accepted", kept by
   accepting any c), `replay_verdict` (under it, s is accepted exactly when it was not before).
   So: a duplicate is refused, an unseen counter in the window is accepted once and marked,
   and an advance neither loses a bit that stays nor keeps one that should be clear.
2. **The same, piece by piece**, easier to read: `replay_duplicate_rejected`,
   `replay_too_old_rejected`, `replay_too_old_forever`, `replay_window_accepts`, `replay_marks`,
   `replay_advance_preserves`, `replay_advance_clears`, `replay_no_alias`, and others.
3. **The code's paths are the model**: `replay_same_block`, `replay_next_block`,
   `replay_behind`, `replay_other_words`. The jump path writes `rpNext` for every word.

What joins 3 to the array code, that `replayAccept` reads word `rpIndex(c)` and writes what those
laws describe, is by inspection of 20 lines: a law over the whole 34-word array exceeds the
kernel's term limit. `tests/c/loop.c` compares the array code with a reference set over 1.1 million
decisions, and `tests/c/interop.c` with BoringTun's validator over 200,000.

## ChaCha20-Poly1305

Nine blocks at a time: two four-way vector batches in lockstep and one scalar block on the
integer units. The first pass gives the Poly1305 key and 512 bytes of keystream, so a packet of
up to 512 bytes is one pass; after it, 576-byte chunks with Poly1305 running one chunk behind
inside the rounds, and one last pass for the tail. A packet of at most 64 bytes is two scalar
blocks. The opener writes plaintext as it authenticates and clears all of it if the tag is wrong.

## Secrets

Keys, chaining keys, transcript hashes, DH results, HMAC states, the keystream, the Poly1305 key
and the expected tags and macs are `Secret<..>`: the compiler refuses a branch, an index, a
division or a trap that depends on one. Values become public only at `declassify`, in the
functions `tests/declassify.expect` lists (the gate compares): ciphertext and plaintext bytes at
the XOR, tags and macs that are sent, public keys, and one-bit verdicts (a tag, a mac, an
all-zero DH, the peer's key). The cookie is declassified where it becomes the AEAD's
plaintext, which is typed public.

Not claimed: that clang keeps the property (a barrier makes select masks opaque; that is not a
proof about clang), anything about speculation, constant time of the wasm engine's compiler,
or the erasing of secrets from the C stack. `ks` is erased as described above; locals are not.

## What is checked, and by what

| Claim | By |
|---|---|
| 83 laws | 82 by Clever's kernel (bit-blasting, LRAT certificates checked by the kernel), 1 (`rot8_is_rotl`, a vector shuffle) by Lean's kernel |
| no input traps any export | `@noabort(strict)` on all 32, by the compiler's checks engine under `CLEVER_TV=strict`: on the optimized intermediate code; the C and wasm backends are tested, not proven |
| no trap in what is shipped | the gate counts trap tokens in the C (`tools/c_tokens.py`, comments stripped), trap instructions in its object and `unreachable` in the wasm: 0, 0 and 0 |
| the primitives are the standards' | published vectors (`tests/vectors/vectors.txt`, made by `tools/vectors.py` from the RFCs, x/crypto and wireguard-go) |
| the protocol is WireGuard's | live interop with BoringTun, both directions |
| tampering is refused | the fuzzer, ASan and UBSan |
| the tests notice | `tests/mutants.sh` (planted bugs), `tools/specmutate.sh` (the laws) |

The laws are about the arithmetic and the decisions: they are not a proof that X25519 computes
the group law, that Poly1305 evaluates its polynomial, or that the Noise handshake is secure.

`clever prove --via lean` re-checks the kernel's 82 laws with Lean's `bv_decide`, which trusts
Lean's native evaluation: 62 reproduce, 20 do not (the Lean generated for functions over secret
arrays and tuples does not go through), 0 disagree. Nothing here rests on it.

`tools/specmutate.sh` plants 381 bugs in 20 functions the laws speak about (a sample where a
function has more than 60): the laws refute 336, 24 do not compile, 20 are likely equivalent, and 1
(in `polyCanon`) escapes the tool's random inputs, though `poly_canon` no longer proves with it.

## wasm

`dist/clever_wg.wasm` is the LLVM route (SIMD128): 0 imports, 0 `unreachable`. Clever's direct
emitter (its verified one) puts a stack guard at each function's entry and a dead `unreachable`
after some returns, so that module can not be free of the instruction; the gate builds it too,
checks that no trap check is reachable from an export, and replays the same cases in both. The
LLVM module has a 256 KiB shadow stack and no guard: no recursion, and call depth is fixed. Place
buffers at or above `__heap_base`.

## Choices that cost

- The window is 1984 counters (wireguard-go and the kernel: about 8000). Wider means a larger
  session; change `RP_WINDOW` and the ring together.
- `Secret<..>` forbids lookup tables, so the fixed-base comb reads whole rows.
- One packet per call: no batching across packets.
