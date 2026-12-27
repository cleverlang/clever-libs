# clever-ssh

The transport and authentication core of SSHv2 in [Clever](../cleverlang), post-quantum by default: the
`mlkem768x25519-sha256` key exchange of OpenSSH 10 and `curve25519-sha256`,
`chacha20-poly1305@openssh.com` and `aes128-gcm@openssh.com`, `ssh-ed25519` host keys and user
authentication, `openssh-key-v1` files, channels with flow control, and mandatory strict key
exchange (Terrapin, CVE-2023-48795). A sans-I/O engine: one C file with a plain C ABI, or one
WebAssembly module with no imports. The host brings sockets, randomness and trust decisions.

- **Cannot trap.** All 68 exports are `@noabort(strict)`: on every build the compiler proves that no input,
  buffer contents or call sequence makes them trap, allocate, recurse or call the host.
  `out/dist/clever_ssh.c` has 0 trap and 0 heap tokens and its object 0 trap instructions;
  `out/dist/clever_ssh.wasm` has 0 `unreachable` and 0 imports. No `unsafe`.
- **Secrets are typed.** Keys, shared secrets, keystream and expected tags are `Secret<..>`, which the compiler keeps
  out of branches, indexes, divisions and traps, through the AES and carry-less multiply instructions too. 32 functions declassify, each listed in
  `tests/declassify.expect`; [docs/DESIGN.md](docs/DESIGN.md) discusses the ones that matter.
- **94 laws, all proven by Clever's kernel**: mpints are canonical and round-trip, framing and padding,
  the strict-kex state machine (only KEXINIT, DH, NEWKEYS reach the keyed phase, and then sequence numbers are
  0), window arithmetic, the encrypted length, the AES key schedule's S-box and Rcon. 34 bugs planted in
  those functions are all refuted by the prover. They are about these functions, not the whole protocol; DESIGN.md says what is not proven.
- **AES on the AES instructions.** aes128-gcm uses AESE/AESMC and PMULL on Arm (AES-NI and PCLMULQDQ on
  x86) through the compiler's intrinsics; without them, and in wasm, the same calls run a constant-time
  bitsliced circuit. The gate tests both builds.
- **Interoperates.** Live with OpenSSH 10.5's `ssh` and `sshd` and with russh 0.65.4, as client and as server, both key
  exchanges, both ciphers, with re-exchanges: 40 sessions, 62 MB compared byte for byte, every gate run.

Not audited. It is a core, not an SSH program.

## Use

```c
#include "clever_ssh.h"                                   /* include/; link what tools/ffi/ship.py builds */

uint64_t st[256]; uint8_t pb[12288], ks[5728];            /* a session: public, public, secret */
ssh_session_init(st, pb, ks, false);                      /* true: a server; then ssh_set_host_key */
ssh_pin_host_key(st, pb, host_public_key);                /* or ssh_host_key + ssh_accept_host_key later */

n = ssh_version_write(st, out, sizeof out);               /* send */
n = ssh_version_read(st, pb, ks, in, in_len);             /* until ssh_version_done(st) */

while ((n = ssh_next(st, pb, ks, out, sizeof out, random96, random32)) != 0) ...   /* send: key exchange */
need = ssh_packet_length(st, ks, first4);                 /* read that many bytes */
n = ssh_recv(st, pb, ks, payload, sizeof payload, packet, need);    /* then ssh_next again */
n = ssh_seal(st, ks, out, sizeof out, message, message_len, random32);             /* send */

n = ssh_auth_request(st, pb, message, sizeof message, seed, user, user_len);       /* client */
e = ssh_auth_check(st, pb, payload, n, key, ev);          /* server; then ssh_auth_accept */
n = ssh_channel_open(...);  e = ssh_channel_in(...);  n = ssh_channel_data(...);
```

A result at or above 2^64 - 256 is an error (`src/wire.clvr`); one from `ssh_recv`, `ssh_packet_length` or
`ssh_channel_in` ends the session and erases its keys (`SSH_ERR_SPACE` excepted). Output buffers must not overlap inputs.
`tests/c/peer.c` is a small client and server; the comments in `src/api.clvr` are the reference.

## Numbers

One recorded run on an Apple M5 Max, one core, 15 alternating rounds, 26 rows, each against two competitors:
**45 wins, 0 ties, 7 losses** (23, 0, 3 against russh 0.65.4; 22, 0, 4 against OpenSSH 10.6p2).
A win is a median ratio of 1.02 or more. Two earlier runs of the same file, repeated because the host was
busier than the recording rule allows, gave the same tally.

| | clever-ssh | russh 0.65.4 | | OpenSSH 10.6p2 | |
|---|---:|---:|---|---:|---|
| mlkem768x25519-sha256 + Ed25519, both sides | 94.34 us | 205.70 us | 2.18x win | 2213.31 us | 23.44x win |
| curve25519-sha256 + Ed25519, both sides | 71.61 us | 116.01 us | 1.62x win | 2173.69 us | 30.12x win |
| chacha20-poly1305 seal + open, 64 B | 422.7 ns | 669.4 ns | 1.58x win | 771.9 ns | 1.82x win |
| chacha20-poly1305 seal + open, 1024 B | 1180.5 ns | 1794.0 ns | 1.52x win | 1874.8 ns | 1.59x win |
| chacha20-poly1305 seal + open, 16384 B | 11.42 us | 21.66 us | 1.90x win | 21.25 us | 1.86x win |
| chacha20-poly1305 seal + open, 32768 B | 22.43 us | 43.12 us | 1.92x win | 42.12 us | 1.88x win |
| aes128-gcm seal + open, 64 B | 40.6 ns | 141.2 ns | 3.48x win | 121.4 ns | 2.99x win |
| aes128-gcm seal + open, 1024 B | 229.9 ns | 317.4 ns | 1.38x win | 297.2 ns | 1.29x win |
| aes128-gcm seal + open, 16384 B | 3310.0 ns | 3131.4 ns | 0.95x **loss** | 2965.1 ns | 0.90x **loss** |
| KEXINIT parse + negotiate | 227.8 ns | 2154.9 ns | 9.45x win | 1628.8 ns | 7.15x win |
| CHANNEL_DATA parse | 2.37 ns | 39.9 ns | 16.81x win | 24.2 ns | 10.11x win |
| openssh-key-v1 parse | 8278.8 ns | 7633.0 ns | 0.92x **loss** | 2691.9 ns | 0.32x **loss** |

The losses: **AES-128-GCM on 16 KiB packets, ratios 0.85 to 0.95** (all three on the AES instructions now;
opening checks the tag before it decrypts, so its two passes are not stitched; 16 KiB open still beats
russh), and the key file, where clever-ssh derives the public key from the seed and compares it, which is
most of that row's time. Before 2026-11-26 Clever had no AES intrinsic and every AES-128-GCM row lost by 2 to 14 times. OpenSSH's
key exchange is slow because its X25519 is a portable reference implementation, so the ratio against russh
is the one to read.
[BENCHMARKS.md](BENCHMARKS.md) has every row, the method, every recorded run and what the numbers do not show; raw logs
are in `bench/results/`.

## Build and test

```sh
tests/run.sh            # the gate (tests/run.sh --full: all of it)
tools/dist.sh           # include/, and C and Wasm in out/dist/, from src/
bench/record.sh         # the benchmark, then BENCHMARKS.md
```

Needs `clever` with the AES intrinsics (cleverlang of 2026-11-25 or later; `CLEVER_BIN`, or a checkout beside this one), clang, node, python3, wabt, cargo, OpenSSH, and
OpenSSL 4 for the benchmark. Third-party code is fetched into `out/` and checked against pinned hashes, never into `$HOME`.

`tests/run.sh --full`: 252 vector lines (1.5 million checks; OpenSSH 10.6p2's own code, RFCs, FIPS 180-4, NIST ACVP; run with the
AES and PMULL instructions and again with `-DCLEVER_NO_HW`), 1.28
million engine checks against reference models, the interop above, 20 Terrapin attacks between real peers (all
refused), 1,000,000 adversarial cases under ASan and UBSan (0 crashes, 0 accepted forgeries; of the Terrapin edits 108,511 were
refused, 4,582 deletions left both sides waiting with nothing accepted, and 12,404 changed only padding, which SSH
authenticates nowhere before the first NEWKEYS), vectors, a session and 13,844 fuzz packets in both wasm modules, 47 planted bugs, all caught, and
34 more in the functions the laws speak about, all refuted by the prover.
