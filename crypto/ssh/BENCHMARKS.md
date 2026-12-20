# Benchmarks

clever-ssh against **russh 0.65.4** (crates.io, its default aws-lc-rs backend) and **OpenSSH
10.6p2** (its own `libssh.a`, with OpenSSL 4.1.0), one core of an Apple M5 Max. This file is
`bench/preamble.md` plus the tables `bench/report.py` makes from the raw log, every row, nothing
dropped: `bench/results/native.txt` (`bench/run.sh` makes both). Development-time runs made while
writing the code are not recorded.

## What is measured

All three run in one process. Every row is calibrated to about 100 ms per implementation and round;
the order rotates each round; a figure is the median over the rounds. The ratio is taken round by
round (competitor's time / clever-ssh's, the same round), and its median is the result: **WIN at 1.02
or more, LOSS at 0.98 or less, tie between**. The rule was fixed before the recorded run. Every
iteration checks its result. Before anything is timed the implementations are checked against each
other: sealed packets byte for byte with OpenSSH's (and russh's, where its padding is not random),
each opening Clever's, exchange hashes and signatures between Clever's client and russh's server, and
the key file's seed in all three.

- **Key exchange**: both sides of one exchange: the client's share, the server's share and secret,
  the exchange hash, the Ed25519 signature over it, the client's secret, hash and *verification*, and
  both sides' key derivation for chacha20-poly1305. Versions and KEXINITs are given. Each side draws
  its own randomness (Clever's host: `arc4random_buf`). No packets, no sockets. Every implementation
  derives what its own code derives: OpenSSH all six keys at 64 bytes, russh a hash for the empty IV
  and MAC keys too, Clever the two cipher keys, as its engine does.
- **Packets**: one whole packet: framing, zero padding, encryption and tag; the length decrypted, the
  packet opened, the padding checked and the payload found. russh: `SealingKey::write` and the
  body of its `cipher::read` without the socket (it copies the packet into its buffer, as it does
  after a read); its GCM draws random padding from its RNG, as it always does. OpenSSH:
  `cipher_crypt` and `cipher_get_length` with the framing of `packet.c`. Clever writes the payload
  to a separate buffer.
- **Parsing**: `kexinit+negotiate`: OpenSSH's 1.6 KB KEXINIT, parsed and negotiated as a server
  (russh `read_kex`; OpenSSH `kex_buf2prop` and `match_list`). `channel-data-1024`: russh's decode
  copies the data into an allocated buffer and OpenSSH allocates a buffer header, as they do per
  message; Clever returns an offset, allocates nothing, and also checks and updates the window.
  `openssh-key-v1`: an unencrypted Ed25519 file to its seed (Clever decodes base64 without
  secret-dependent branches, derives the public key from the seed and compares it; that scalar
  multiplication is most of its time in this row).

russh's crate-private code is reached by adding one file, `bench/rust/bench_shim.rs`, to a copy of
its published sources; nothing else in it changes. OpenSSH's is called from `bench/c/ossh.c`. Both
downloads are pinned by SHA-256.

## What to read into it, and what not

- **AES-128-GCM runs on the AES instructions on all three sides.** clever-ssh calls the compiler's AES
  and carry-less multiply intrinsics (AESE/AESMC, PMULL/PMULL2) from C the compiler wrote; russh
  (aws-lc) and OpenSSH (OpenSSL) use hand-written assembly. Until 2026-11-26 Clever had no AES
  intrinsic and `src/aes.clvr` was bitsliced software, 2 to 14 times slower on these rows (the
  2026-11-25 logs below). Opening checks the tag before decrypting, in two passes; sealing stitches
  GHASH into the counter mode. Built with `-DCLEVER_NO_HW`, or as wasm, the same source runs the
  intrinsics' constant-time reference bodies; those builds are not timed here.
- **OpenSSH's key exchange is slow by choice of code, not by this build.** Its X25519 is the
  portable reference implementation (`smult_curve25519_ref.c`), about 550 us per scalar
  multiplication here with or without the hardening flags its configure adds, four per exchange. A
  ratio above 20 says that, not that Clever's X25519 is 20 times a fast one; russh's ratio is the
  meaningful one.
- OpenSSH is built with its default hardening (`-ftrapv`, stack protector, zeroed registers and
  automatic variables) and `-O3 -mcpu=native`, linked to Homebrew's OpenSSL 4.1.0 as shipped.
- One machine, one core, warm caches, in memory. Not measured: other CPUs (the vector code is written
  for 128-bit SIMD; SHA-2, AES and carry-less multiplication use Arm instructions), networks, concurrency,
  wasm speed. Every implementation's bigger costs in real use (system calls, scheduling) are absent.
- Parsing rows take nanoseconds to microseconds once per message or connection.
- No DIT bit is set by any of the three.

## The recorded runs

The headline is a run that met a criterion about the machine, not about a result (`bench/record.sh`):
no other repository's heavy job overlapped it, and the 1-minute load average was below 6 at its start
and end. Runs that miss it are repeated, and every log stays in `bench/results/`, listed here. Overlap was
recorded from the first run on, and that it disqualifies a run was decided before that run's results
were looked at; the load rule was added after seeing the second run, whose first row took twice as
long for all three implementations, and before the third. The third met both rules and was the headline until
the sources of the two ciphers were merged into `src/cipher.clvr`, which renamed symbols in `dist/`; runs
after it are of that file. Each log's header names the SHA-256 of the `dist/clever_ssh.c` it timed (the first
logs' commit ids are from before the local history was tidied). The runs of 2026-11-26 time
AES-128-GCM on the AES instructions (commit 16c901a); the first two missed the load rule and were
repeated, and all three have the same tally. Short disturbances remain in every run: compare a row's
min..max.

| Log | dist/clever_ssh.c | other heavy jobs (of samples) | load at start, end | mlkem768x25519 (Clever, russh, OpenSSH) | vs russh (wins, ties, losses) | vs OpenSSH |
|---|---|---|---|---|---|---|
| `native-2026-11-25T100658Z.txt` | 419fec485e8c89e6 | 36 of 74 | 2.31, 3.10 |  93.34 us , 201.04 us , 2176.93 us  |  16 , 0 , 10  |  16 , 0 , 10  |
| `native-2026-11-25T101055Z.txt` | 419fec485e8c89e6 | 0 of 74 | 2.20, 6.28 |  211.82 us , 480.70 us , 4498.87 us  |  16 , 0 , 10  |  16 , 0 , 10  |
| `native-2026-11-25T102140Z.txt` | 419fec485e8c89e6 | 0 of 77 | 5.23, 4.81 |  93.71 us , 202.68 us , 2197.76 us  |  16 , 0 , 10  |  16 , 0 , 10  |
| `native-2026-11-25T131226Z.txt` | a76b6f8f79b9d68f | 0 of 73 | 4.35, 4.52 |  93.32 us , 202.73 us , 2194.15 us  |  16 , 0 , 10  |  16 , 0 , 10  |
| `native-2026-11-26T062956Z.txt` | 5b865bd7b29d41f3 | 0 of 76 | 5.97, 7.24 |  103.15 us , 298.33 us , 2409.32 us  |  23 , 0 , 3  |  22 , 0 , 4  |
| `native-2026-11-26T063743Z.txt` | 5b865bd7b29d41f3 | 0 of 76 | 6.36, 4.17 |  100.30 us , 222.28 us , 2405.16 us  |  23 , 0 , 3  |  22 , 0 , 4  |
| `native.txt` (headline) | 5b865bd7b29d41f3 | 0 of 74 | 4.78, 2.15 |  94.34 us , 205.70 us , 2213.31 us  |  23 , 0 , 3  |  22 , 0 , 4  |

## Results

- date: 2026-11-26T06:41:17Z
- machine: Apple M5 Max, macOS 27.3, 18 cores
- commit: 16c901a; dist/clever_ssh.c sha256 5b865bd7b29d41f3
- clever-ssh: Apple clang version 21.0.0 (clang-2100.3.34.2), -O3 -mcpu=native, a separate object
- russh 0.65.4 (crates.io): rustc 1.98.1 (48a229cea 2026-09-01), --release, -C target-cpu=native, lto=fat, codegen-units=1, aws-lc-rs backend
- OpenSSH 10.6p2 libssh.a: configure CFLAGS='-O3 -mcpu=native' plus its default hardening flags; OpenSSL 4.1.0 23 Oct 2026
- rounds: 15 of about 100 ms per row and implementation, order rotated each round
- load average at start: { 4.78 5.12 5.54 }
- verified before timing: 74 cross-checks (packets byte for byte, exchange hashes, signatures, key files)
- load average at end: { 2.15 3.92 4.98 }
- samples (every 2 s) that saw another repository's heavy job: 0 of 74

### Key exchange (both sides; the host key signature made and verified; keys derived)

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| mlkem768x25519-sha256+ed25519 | 94.34 us | 205.70 us | 2.18x (2.16..2.55) | WIN | 2213.31 us | 23.44x (23.03..24.06) | WIN |
| curve25519-sha256+ed25519 | 71.61 us | 116.01 us | 1.62x (1.58..1.65) | WIN | 2173.69 us | 30.12x (29.59..31.34) | WIN |

### chacha20-poly1305@openssh.com: seal + open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 422.7 ns (0.15 GB/s) | 669.4 ns (0.10 GB/s) | 1.58x (1.57..1.63) | WIN | 771.9 ns (0.08 GB/s) | 1.82x (1.81..1.84) | WIN |
| 1024 | 1180.5 ns (0.87 GB/s) | 1794.0 ns (0.57 GB/s) | 1.52x (1.46..1.54) | WIN | 1874.8 ns (0.55 GB/s) | 1.59x (1.53..1.60) | WIN |
| 16384 | 11.42 us (1.43 GB/s) | 21.66 us (0.76 GB/s) | 1.90x (1.87..1.94) | WIN | 21.25 us (0.77 GB/s) | 1.86x (1.82..1.89) | WIN |
| 32768 | 22.43 us (1.46 GB/s) | 43.12 us (0.76 GB/s) | 1.92x (1.90..1.98) | WIN | 42.12 us (0.78 GB/s) | 1.88x (1.85..2.16) | WIN |

### chacha20-poly1305@openssh.com: seal

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 183.5 ns (0.35 GB/s) | 330.0 ns (0.19 GB/s) | 1.80x (1.76..1.84) | WIN | 341.4 ns (0.19 GB/s) | 1.86x (1.83..1.87) | WIN |
| 1024 | 572.6 ns (1.79 GB/s) | 880.5 ns (1.16 GB/s) | 1.54x (1.38..1.55) | WIN | 885.8 ns (1.16 GB/s) | 1.55x (1.39..1.57) | WIN |
| 16384 | 5877.3 ns (2.79 GB/s) | 10.64 us (1.54 GB/s) | 1.81x (1.80..1.83) | WIN | 10.44 us (1.57 GB/s) | 1.78x (1.77..1.80) | WIN |
| 32768 | 11.57 us (2.83 GB/s) | 21.09 us (1.55 GB/s) | 1.81x (1.80..1.84) | WIN | 20.64 us (1.59 GB/s) | 1.78x (1.77..1.83) | WIN |

### chacha20-poly1305@openssh.com: open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 229.8 ns (0.28 GB/s) | 329.6 ns (0.19 GB/s) | 1.43x (1.39..1.52) | WIN | 417.1 ns (0.15 GB/s) | 1.81x (1.78..2.07) | WIN |
| 1024 | 584.3 ns (1.75 GB/s) | 889.0 ns (1.15 GB/s) | 1.52x (1.49..1.55) | WIN | 955.9 ns (1.07 GB/s) | 1.64x (1.60..1.67) | WIN |
| 16384 | 5465.0 ns (3.00 GB/s) | 10.84 us (1.51 GB/s) | 1.98x (1.95..2.02) | WIN | 10.27 us (1.60 GB/s) | 1.88x (1.87..1.93) | WIN |
| 32768 | 10.68 us (3.07 GB/s) | 21.35 us (1.54 GB/s) | 2.00x (1.77..2.03) | WIN | 20.52 us (1.60 GB/s) | 1.91x (1.70..1.94) | WIN |

### aes128-gcm@openssh.com: seal + open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 40.6 ns (1.58 GB/s) | 141.2 ns (0.45 GB/s) | 3.48x (3.38..3.58) | WIN | 121.4 ns (0.53 GB/s) | 2.99x (2.94..3.05) | WIN |
| 1024 | 229.9 ns (4.45 GB/s) | 317.4 ns (3.23 GB/s) | 1.38x (1.37..1.39) | WIN | 297.2 ns (3.45 GB/s) | 1.29x (1.28..1.31) | WIN |
| 16384 | 3310.0 ns (4.95 GB/s) | 3131.4 ns (5.23 GB/s) | 0.95x (0.94..0.96) | **LOSS** | 2965.1 ns (5.53 GB/s) | 0.90x (0.88..0.90) | **LOSS** |

### aes128-gcm@openssh.com: seal

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 19.6 ns (3.27 GB/s) | 73.0 ns (0.88 GB/s) | 3.73x (3.65..3.77) | WIN | 65.7 ns (0.97 GB/s) | 3.36x (3.20..3.48) | WIN |
| 1024 | 117.0 ns (8.75 GB/s) | 159.4 ns (6.42 GB/s) | 1.36x (1.33..1.38) | WIN | 152.1 ns (6.73 GB/s) | 1.30x (1.28..1.35) | WIN |
| 16384 | 1684.0 ns (9.73 GB/s) | 1522.7 ns (10.76 GB/s) | 0.90x (0.90..1.17) | **LOSS** | 1564.0 ns (10.48 GB/s) | 0.93x (0.92..0.93) | **LOSS** |

### aes128-gcm@openssh.com: open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 19.8 ns (3.23 GB/s) | 67.5 ns (0.95 GB/s) | 3.40x (3.31..3.48) | WIN | 58.1 ns (1.10 GB/s) | 2.94x (2.90..2.96) | WIN |
| 1024 | 121.3 ns (8.44 GB/s) | 155.5 ns (6.58 GB/s) | 1.28x (1.26..1.29) | WIN | 135.4 ns (7.56 GB/s) | 1.12x (1.11..1.13) | WIN |
| 16384 | 1636.9 ns (10.01 GB/s) | 1731.1 ns (9.46 GB/s) | 1.06x (1.05..1.06) | WIN | 1389.8 ns (11.79 GB/s) | 0.85x (0.85..0.85) | **LOSS** |

### Parsing

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| kexinit+negotiate | 227.8 ns | 2154.9 ns | 9.45x (9.37..11.92) | WIN | 1628.8 ns | 7.15x (7.11..7.31) | WIN |
| channel-data-1024 | 2.37 ns | 39.9 ns | 16.81x (16.16..17.40) | WIN | 24.2 ns | 10.11x (9.76..10.43) | WIN |
| openssh-key-v1 | 8278.8 ns | 7633.0 ns | 0.92x (0.91..0.93) | **LOSS** | 2691.9 ns | 0.32x (0.32..0.33) | **LOSS** |

### Tally

| Against | wins | ties | losses |
|---|---:|---:|---:|
| russh 0.65.4 | 23 | 0 | 3 |
| OpenSSH 10.6p2 | 22 | 0 | 4 |
| total | 45 | 0 | 7 |
