# Design

## Shape

A sans-I/O engine. The host owns three buffers per session: `st` (256 words, public: phases,
sequence numbers, negotiated algorithms, channels), `pb` (12,288 bytes, public: versions, KEXINITs,
shares, the host key, the session id) and `ks` (5,728 bytes, `Secret<U8>`: keys, the host seed, the
ephemeral secrets). It brings bytes, 96 fresh random bytes per `ssh_next` and 32 of padding per
packet, and the decision to trust a host key. Nothing allocates, recurses, or calls out.

| File | What |
|---|---|
| `src/wire.clvr` | RFC 4251 types, name-lists, mpints, the identification string, packet framing |
| `src/cipher.clvr`, `src/aes.clvr` | the packet ciphers: chacha20-poly1305@openssh.com; AES-128 on the AES instructions, aes128-gcm@openssh.com |
| `src/kex.clvr` | strict kex state machine, KEXINIT and negotiation, both key exchanges, exchange hash, key derivation |
| `src/session.clvr` | the engine: receive, send, phases, NEWKEYS, re-exchange |
| `src/auth_chan.clvr` | publickey authentication, openssh-key-v1, channels and flow control |
| `src/api.clvr` | the exports |
| `src/laws.clvr` | the laws |
| `x25519 fe51 safegcd edbase ed25519 sign mlkem mlkem_arith keccak hash sha2 .clvr` | primitives, adapted from clever-wg, clever-tls13, clever-pq and cleverlang's lib/crypto |

## Strict key exchange (Terrapin, CVE-2023-48795)

Terrapin inserts plaintext packets into the unauthenticated handshake, so that sequence numbers are
off by exactly the number of encrypted packets it then deletes. The engine's answers:

1. **The message filter.** `phaseNext` is the only way a phase changes, for what is received and for
   what is sent. In the first exchange each phase accepts one message: KEXINIT, the other side's DH
   message, NEWKEYS. IGNORE, DEBUG, UNIMPLEMENTED, EXT_INFO and anything else end the session.
2. **The reset.** `seqNext` gives 0 after NEWKEYS in each direction, at every exchange.
3. **Not optional.** A peer whose first KEXINIT lacks the strict marker is refused. OpenSSH since 9.6
   and russh announce it; older peers cannot connect. The marker counts only in the first KEXINIT, and
   only the other role's marker counts.
4. **No wrap.** Sequence number 2^32 - 1 is never used, so no ChaCha20 nonce comes twice; the GCM
   counter has the same limit. `ssh_rekey_due` says when to re-exchange (2^30 bytes, 2^31 packets).

A packet that fails any check ends the session: `ks` is erased, `st` remembers the error, the output
buffer holds no plaintext.

Not covered: before the first NEWKEYS, padding bytes are authenticated by nothing (RFC 4253); an
attacker can change them and no peer can tell. The fuzzer's count of refused Terrapin edits leaves out two kinds, reported
beside it: edits that hit only such padding (both sides must then agree on everything), and deletions after which both
sides wait for each other (nothing is accepted, and nothing can be sent). The peer's DISCONNECT is
honoured at any time, as in OpenSSH; before NEWKEYS anyone on the path can send one.

## Ciphers

`chacha20-poly1305@openssh.com`: the MAC covers the encrypted length, so its 16-byte blocks sit 4
bytes out of step with the body's. The bulk loop fuses 9 ChaCha blocks and 36 Poly1305 blocks per 576
bytes, with a 4-byte carry between chunks when sealing. A packet with at most 128 body bytes has
functions of its own (`cpSealSmall`, `cpOpenSmall`) with small frames, since the secret part of a frame is erased
after every call: one 4-way batch whose lanes are, when sealing, the header block (under the other key), the
Poly1305 key and two body blocks. The small open checks the tag before it decrypts; the bulk open is one pass.
Both clear the output on a bad tag before the error is returned. The length is decrypted before
it is authenticated, as the cipher requires: it bounds how much to read and nothing else, and a packet of another
size than announced is refused.

`aes128-gcm@openssh.com`: AES-128 is the compiler's AES intrinsics (`aesEncRound4`, `aesEncLastRound4`,
`aesSubWord`; cleverlang's `Clever/Prelude/hw.clvr`), eight counter blocks at a time: AESE and AESMC on Arm,
AES-NI on x86, and where the target has neither (`-DCLEVER_NO_HW`, wasm) the intrinsics' reference bodies,
a constant-time bitsliced circuit (Boyar and Peralta's S-box) with no table and no branch. GHASH is
`clmulLo` and `clmulHi` (PMULL and PMULL2, or PCLMULQDQ) in POLYVAL's convention, sixteen blocks per
reduction, with the powers H^1 .. H^16 and the same with their halves exchanged in the context (sealing: four
products a block and no operand to prepare). Opening, where GHASH runs alone, takes Karatsuba's three products and
prepares the operands of two blocks at once: the multiplier is the limit on Zen 5. A seal of at most 112 body bytes
has a function of its own, one batch of AES. Sealing stitches
GHASH into the counter mode: each sixteen-block group is hashed as soon as it is ciphertext, so AES
rounds and carry-less products overlap. Opening checks the tag before anything is decrypted, so its
two passes stay apart. Whole groups go from the payload to the packet, or back, with no copy between. The gate runs the vectors with the instructions and with `-DCLEVER_NO_HW`.
Before 2026-11-26 the compiler had no AES intrinsic and this AES was bitsliced software, up to 14 times
slower than OpenSSH's (the earlier logs in `bench/results/`).

## Secrets

Keys, seeds, ephemeral secrets, shared secrets, keystream, MAC state and expected tags are
`Secret<..>`: the compiler rejects a branch, index, division or trap that depends on one. What leaves
is listed in `tests/declassify.expect` (checked on every run): ciphertext and tags, opened plaintext,
public keys, signatures, the exchange hash, verdicts, and the items below. The hardware intrinsics (AES
rounds, carry-less multiplication) take secret operands and give secret results, and the compiler
checks their reference bodies as constant time with every value secret (SPEC-v1 §8.3), so GHASH's key
and state stay secret through PMULL; that the instructions take data-independent time is assumed.

- `wire.mpintSecret`: how many leading zero bytes K has, and its top bit. They are the mpint's length, which SSH
  hashes; no implementation can hide it. The hybrid exchange encodes K as a string and has no such leak.
- `auth_chan`: a key file's line structure and length fields, not its contents.
- `cipher.nonceWords`: the GCM IV.

This is a property of the source, checked by the compiler, with barriers against clang undoing it. It
is not a proof about the machine code, speculation, or erasure of registers and stack.

## What is proven

94 laws, all by Clever's kernel (bit-blasted with the LRAT certificate checked, or closed claims evaluated):
85 in `src/laws.clvr`, 7 in `mlkem_arith.clvr`, 2 in `keccak.clvr`. About functions the engine runs:

- **mpint**: reading what is written gives the value back; what is written is canonical, the
  shortest, and the *only* canonical encoding of its value (so the two are inverse bijections). For
  U64 values; the 32-byte form shares `mpintLen` and `mpintOk`, and is tested against a reference.
- **framing**: padding is at least 4 and at most 27 bytes, aligned, minimal; the length field cannot overflow and is
  one the receiver takes; framing then unframing is the identity on lengths; an accepted frame's
  payload is nonempty and inside the packet, whatever the fields say.
- **strict kex**: exactly one message per phase; the keyed phase is reached by the three packets KEXINIT,
  DH, NEWKEYS and no others, not sooner, and then the number is 0 whatever it was; NEWKEYS, DH and KEXINIT only in turn, also in
  re-exchanges; what we may send is what a peer with the same rules accepts; numbers strictly grow and stay
  below 2^32.
- **windows**: no addition passes 2^32 - 1, no take passes the window or the maximum, both are exact.
- **the encrypted length**: a round trip both ways, hence a bijection, for every keystream; and it is malleable,
  which is why the MAC covers it.
- base64 digits, ChaCha20's and Poly1305's algebra, X25519's reductions, selects, ML-KEM's rounding.
- **AES**: `aesSubWord`, the key schedule's SubWord, is FIPS 197's S-box on every byte value in every lane
  (by evaluation of the intrinsic's reference body; that AESE computes the same is the compiler's tested
  assumption), and the Rcon recurrence gives FIPS 197's ten constants.

Lean was asked for a second opinion (`clever prove --via lean`): its automatic tactic reproves 54 of the 79
laws of `laws.clvr` at that time; for the other 25 it stops with "a potentially spurious counterexample", which is neither a proof nor a
refutation. (Lean's side uses `bv_decide`, with its native axiom.) The gate requires Clever's kernel only.

**Not proven**: that the engine as a whole implements SSH, that AES, GHASH, SHA-2, ML-KEM or Ed25519 compute
their specifications, or anything cryptographic. Those rest on vectors, interop and fuzzing. `@noabort(strict)` is
proven for all 68 exports on every build. clang and the CPU are trusted.

## Tests

`tests/run.sh` (its head lists the steps). Expected outputs come from elsewhere: OpenSSH 10.6p2's own code
(`tests/vectors/genvec.c`: packets, exchanges, hashes, keys, signed requests, key files), RFC 4251, 7748, 8032, FIPS
180-4, NIST ACVP, reference models written from the RFCs, and live OpenSSH and russh peers. `tests/mutants.sh`
plants bugs and requires a test to fail, `tests/lawmutants.sh` plants more in the functions the laws speak about and
requires the prover to refute a law; the first run of the former let six through (among them "strict kex is optional"), and the
directed tests in `tests/c/loop.c` are the result. (`tools/specmutate.sh` runs `clever spec-mutate`, which samples random
inputs; its survivors in the guarded functions are mostly inputs it never drew.)

RFC 5647 publishes no test vectors; the GCM packets are OpenSSH's (OpenSSL's).

## Limits

Ed25519 host and user keys only; no RSA, ECDSA, certificates, agents or password authentication; no compression, no MAC
algorithms (both ciphers are AEADs); key files under a passphrase are recognised, not opened; 16
channels; KEXINITs up to 8 KB; packets up to 256 KiB. No EXT_INFO is sent. Not audited.
