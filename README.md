# clever-ssh

The transport and authentication core of SSHv2 in [Clever](../cleverlang), post-quantum by default: the
`mlkem768x25519-sha256` key exchange of OpenSSH 10 and `curve25519-sha256`,
`chacha20-poly1305@openssh.com` and `aes128-gcm@openssh.com`, `ssh-ed25519` host keys and user
authentication, `openssh-key-v1` files, channels with flow control, and mandatory strict key
exchange (Terrapin, CVE-2023-48795). A sans-I/O engine: one C file with a plain C ABI, or one
WebAssembly module with no imports. The host brings sockets, randomness and trust decisions.

- **Cannot trap.** All 68 exports are `@noabort(strict)`: on every build the compiler proves that no input,
  buffer contents or call sequence makes them trap, allocate, recurse or call the host.
  `dist/clever_ssh.c` has 0 trap and 0 heap tokens and its object 0 trap instructions;
  `dist/clever_ssh.wasm` has 0 `unreachable` and 0 imports. No `unsafe`.
- **Secrets are typed.** Keys, shared secrets, keystream and expected tags are `Secret<..>`, which the compiler keeps
  out of branches, indexes, divisions and traps. 32 functions declassify, each listed in
  `tests/declassify.expect`; [docs/DESIGN.md](docs/DESIGN.md) discusses the ones that matter.
- **89 laws, all proven by Clever's kernel**: mpints are canonical and round-trip, framing and padding,
  the strict-kex state machine (only KEXINIT, DH, NEWKEYS reach the keyed phase, and then sequence numbers are
  0), window arithmetic, the encrypted length. 33 bugs planted in those functions are all refuted by the
  prover. They are about these functions, not the whole protocol; DESIGN.md says what is not proven.
- **Interoperates.** Live with OpenSSH 10.5's `ssh` and `sshd` and with russh 0.65.4, as client and as server, both key
  exchanges, both ciphers, with re-exchanges: 40 sessions, 62 MB compared byte for byte, every gate run.

Not audited. It is a core, not an SSH program. AES-GCM is slow here (no AES instructions): see below.

## Use

```c
#include "clever_ssh.h"                                   /* dist/ */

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

A result at or above 2^64 - 256 is an error (`src/wire.clv`); one from `ssh_recv`, `ssh_packet_length` or
`ssh_channel_in` ends the session and erases its keys (`SSH_ERR_SPACE` excepted). Output buffers must not overlap inputs.
`tests/c/peer.c` is a small client and server; the comments in `src/api.clv` are the reference.

## Numbers

One recorded run on an Apple M5 Max, one core, 15 alternating rounds, 26 rows, each against two competitors:
**32 wins, 0 ties, 20 losses** (16, 0, 10 against russh 0.65.4; 16, 0, 10 against OpenSSH 10.6p2).
A win is a median ratio of 1.02 or more.

| | clever-ssh | russh 0.65.4 | | OpenSSH 10.6p2 | |
|---|---:|---:|---|---:|---|
| mlkem768x25519-sha256 + Ed25519, both sides | 93.32 us | 202.73 us | 2.17x win | 2194.15 us | 23.51x win |
| curve25519-sha256 + Ed25519, both sides | 71.28 us | 114.21 us | 1.60x win | 2167.76 us | 30.49x win |
| chacha20-poly1305 seal + open, 64 B | 420.5 ns | 656.5 ns | 1.56x win | 765.7 ns | 1.82x win |
| chacha20-poly1305 seal + open, 1024 B | 1163.5 ns | 1768.0 ns | 1.52x win | 1852.6 ns | 1.59x win |
| chacha20-poly1305 seal + open, 16384 B | 11.45 us | 21.65 us | 1.89x win | 21.16 us | 1.84x win |
| chacha20-poly1305 seal + open, 32768 B | 22.41 us | 43.06 us | 1.92x win | 42.07 us | 1.88x win |
| aes128-gcm seal + open, 64 B | 326.2 ns | 144.1 ns | 0.44x **loss** | 123.6 ns | 0.38x **loss** |
| aes128-gcm seal + open, 1024 B | 2888.9 ns | 321.3 ns | 0.11x **loss** | 294.2 ns | 0.10x **loss** |
| aes128-gcm seal + open, 16384 B | 41.87 us | 3146.2 ns | 0.07x **loss** | 2983.3 ns | 0.07x **loss** |
| KEXINIT parse + negotiate | 232.7 ns | 2188.0 ns | 9.43x win | 1657.1 ns | 7.10x win |
| CHANNEL_DATA parse | 2.37 ns | 39.9 ns | 16.86x win | 24.0 ns | 10.08x win |
| openssh-key-v1 parse | 8455.7 ns | 7830.5 ns | 0.93x **loss** | 2719.7 ns | 0.32x **loss** |

The losses: **every AES-128-GCM row, by 2 to 14 times** (bitsliced software AES against AES instructions), and the key
file, where clever-ssh derives the public key from the seed and compares it, which is most of that row's time. OpenSSH's key exchange is slow
because its X25519 is a portable reference implementation, so the ratio against russh is the one to read.
[BENCHMARKS.md](BENCHMARKS.md) has every row, the method, every recorded run and what the numbers do not show; raw logs
are in `bench/results/`.

## Build and test

```sh
tests/run.sh            # the gate (tests/run.sh --full: all of it)
tools/dist.sh           # dist/ from src/
bench/record.sh         # the benchmark, then BENCHMARKS.md
```

Needs `clever` (`CLEVER_BIN`, or a cleverlang checkout beside this one), clang, node, python3, wabt, cargo, OpenSSH, and
OpenSSL 4 for the benchmark. Third-party code is fetched into `out/` and checked against pinned hashes, never into `$HOME`.

`tests/run.sh --full`: 252 vector lines (1.5 million checks; OpenSSH 10.6p2's own code, RFCs, FIPS 180-4, NIST ACVP), 1.28
million engine checks against reference models, the interop above, 20 Terrapin attacks between real peers (all
refused), 1,000,000 adversarial cases under ASan and UBSan (0 crashes, 0 accepted forgeries; of the Terrapin edits 108,511 were
refused, 4,582 deletions left both sides waiting with nothing accepted, and 12,404 changed only padding, which SSH
authenticates nowhere before the first NEWKEYS), vectors, a session and 13,844 fuzz packets in both wasm modules, 41 planted bugs, all caught, and
33 more in the functions the laws speak about, all refuted by the prover.
