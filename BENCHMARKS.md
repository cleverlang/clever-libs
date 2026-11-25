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

- **AES-128-GCM is lost, by a lot, everywhere.** russh (aws-lc) and OpenSSH (OpenSSL) use the CPU's
  AES instructions. Clever has no AES intrinsic, so `src/aes.clv` is a bitsliced software AES, which
  is constant time but more than ten times slower on long packets. On hardware with AES
  instructions, prefer chacha20-poly1305 with this library.
- **OpenSSH's key exchange is slow by choice of code, not by this build.** Its X25519 is the
  portable reference implementation (`smult_curve25519_ref.c`), about 550 us per scalar
  multiplication here with or without the hardening flags its configure adds, four per exchange. A
  ratio above 20 says that, not that Clever's X25519 is 20 times a fast one; russh's ratio is the
  meaningful one.
- OpenSSH is built with its default hardening (`-ftrapv`, stack protector, zeroed registers and
  automatic variables) and `-O3 -mcpu=native`, linked to Homebrew's OpenSSL 4.1.0 as shipped.
- One machine, one core, warm caches, in memory. Not measured: other CPUs (the vector code is written
  for 128-bit SIMD; SHA-2 and carry-less multiplication use Arm instructions), networks, concurrency,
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
the sources of the two ciphers were merged into `src/cipher.clv`, which renamed symbols in `dist/`; runs
after it are of that file. Each log's header names the SHA-256 of the `dist/clever_ssh.c` it timed (the first
logs' commit ids are from before the local history was tidied). Short disturbances remain in
every run: compare a row's min..max.

| Log | dist/clever_ssh.c | other heavy jobs (of samples) | load at start, end | mlkem768x25519 (Clever, russh, OpenSSH) | vs russh (wins, ties, losses) | vs OpenSSH |
|---|---|---|---|---|---|---|
| `native-2026-11-25T100658Z.txt` | 419fec485e8c89e6 | 36 of 74 | 2.31, 3.10 |  93.34 us , 201.04 us , 2176.93 us  |  16 , 0 , 10  |  16 , 0 , 10  |
| `native-2026-11-25T101055Z.txt` | 419fec485e8c89e6 | 0 of 74 | 2.20, 6.28 |  211.82 us , 480.70 us , 4498.87 us  |  16 , 0 , 10  |  16 , 0 , 10  |
| `native-2026-11-25T102140Z.txt` | 419fec485e8c89e6 | 0 of 77 | 5.23, 4.81 |  93.71 us , 202.68 us , 2197.76 us  |  16 , 0 , 10  |  16 , 0 , 10  |
| `native.txt` (headline) | a76b6f8f79b9d68f | 0 of 73 | 4.35, 4.52 |  93.32 us , 202.73 us , 2194.15 us  |  16 , 0 , 10  |  16 , 0 , 10  |

## Results

- date: 2026-11-25T13:12:26Z
- machine: Apple M5 Max, macOS 27.3, 18 cores
- commit: 38862b2; dist/clever_ssh.c sha256 a76b6f8f79b9d68f
- clever-ssh: Apple clang version 21.0.0 (clang-2100.3.34.2), -O3 -mcpu=native, a separate object
- russh 0.65.4 (crates.io): rustc 1.98.1 (48a229cea 2026-09-01), --release, -C target-cpu=native, lto=fat, codegen-units=1, aws-lc-rs backend
- OpenSSH 10.6p2 libssh.a: configure CFLAGS='-O3 -mcpu=native' plus its default hardening flags; OpenSSL 4.1.0 23 Oct 2026
- rounds: 15 of about 100 ms per row and implementation, order rotated each round
- load average at start: { 4.35 5.05 5.45 }
- verified before timing: 74 cross-checks (packets byte for byte, exchange hashes, signatures, key files)
- load average at end: { 4.52 4.89 5.32 }
- samples (every 2 s) that saw another repository's heavy job: 0 of 73

### Key exchange (both sides; the host key signature made and verified; keys derived)

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| mlkem768x25519-sha256+ed25519 | 93.32 us | 202.73 us | 2.17x (2.00..2.20) | WIN | 2194.15 us | 23.51x (21.25..23.96) | WIN |
| curve25519-sha256+ed25519 | 71.28 us | 114.21 us | 1.60x (1.59..1.64) | WIN | 2167.76 us | 30.49x (30.09..30.65) | WIN |

### chacha20-poly1305@openssh.com: seal + open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 420.5 ns (0.15 GB/s) | 656.5 ns (0.10 GB/s) | 1.56x (1.54..1.63) | WIN | 765.7 ns (0.08 GB/s) | 1.82x (1.81..2.04) | WIN |
| 1024 | 1163.5 ns (0.88 GB/s) | 1768.0 ns (0.58 GB/s) | 1.52x (1.50..1.54) | WIN | 1852.6 ns (0.55 GB/s) | 1.59x (1.58..1.60) | WIN |
| 16384 | 11.45 us (1.43 GB/s) | 21.65 us (0.76 GB/s) | 1.89x (1.85..1.96) | WIN | 21.16 us (0.77 GB/s) | 1.84x (1.80..1.89) | WIN |
| 32768 | 22.41 us (1.46 GB/s) | 43.06 us (0.76 GB/s) | 1.92x (1.90..1.93) | WIN | 42.07 us (0.78 GB/s) | 1.88x (1.86..1.89) | WIN |

### chacha20-poly1305@openssh.com: seal

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 184.8 ns (0.35 GB/s) | 333.4 ns (0.19 GB/s) | 1.80x (1.79..1.83) | WIN | 344.5 ns (0.19 GB/s) | 1.87x (1.85..1.91) | WIN |
| 1024 | 575.0 ns (1.78 GB/s) | 886.5 ns (1.16 GB/s) | 1.54x (1.52..1.55) | WIN | 891.0 ns (1.15 GB/s) | 1.55x (1.54..1.56) | WIN |
| 16384 | 5937.1 ns (2.76 GB/s) | 10.74 us (1.52 GB/s) | 1.81x (1.80..1.89) | WIN | 10.54 us (1.55 GB/s) | 1.78x (1.74..1.82) | WIN |
| 32768 | 11.70 us (2.80 GB/s) | 21.48 us (1.53 GB/s) | 1.83x (1.81..2.16) | WIN | 21.03 us (1.56 GB/s) | 1.80x (1.77..1.92) | WIN |

### chacha20-poly1305@openssh.com: open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 231.5 ns (0.28 GB/s) | 330.8 ns (0.19 GB/s) | 1.43x (1.40..1.44) | WIN | 418.3 ns (0.15 GB/s) | 1.81x (1.76..1.84) | WIN |
| 1024 | 584.5 ns (1.75 GB/s) | 893.0 ns (1.15 GB/s) | 1.53x (1.51..1.54) | WIN | 958.5 ns (1.07 GB/s) | 1.64x (1.63..1.65) | WIN |
| 16384 | 5467.1 ns (3.00 GB/s) | 10.89 us (1.50 GB/s) | 1.99x (1.89..2.00) | WIN | 10.41 us (1.57 GB/s) | 1.90x (1.79..1.99) | WIN |
| 32768 | 10.78 us (3.04 GB/s) | 21.74 us (1.51 GB/s) | 2.02x (2.00..2.03) | WIN | 20.64 us (1.59 GB/s) | 1.92x (1.90..1.93) | WIN |

### aes128-gcm@openssh.com: seal + open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 326.2 ns (0.20 GB/s) | 144.1 ns (0.44 GB/s) | 0.44x (0.44..0.45) | **LOSS** | 123.6 ns (0.52 GB/s) | 0.38x (0.38..0.38) | **LOSS** |
| 1024 | 2888.9 ns (0.35 GB/s) | 321.3 ns (3.19 GB/s) | 0.11x (0.11..0.12) | **LOSS** | 294.2 ns (3.48 GB/s) | 0.10x (0.10..0.10) | **LOSS** |
| 16384 | 41.87 us (0.39 GB/s) | 3146.2 ns (5.21 GB/s) | 0.07x (0.07..0.08) | **LOSS** | 2983.3 ns (5.49 GB/s) | 0.07x (0.07..0.07) | **LOSS** |

### aes128-gcm@openssh.com: seal

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 162.9 ns (0.39 GB/s) | 74.3 ns (0.86 GB/s) | 0.46x (0.45..0.46) | **LOSS** | 66.1 ns (0.97 GB/s) | 0.40x (0.40..0.43) | **LOSS** |
| 1024 | 1436.1 ns (0.71 GB/s) | 160.3 ns (6.39 GB/s) | 0.11x (0.11..0.11) | **LOSS** | 152.5 ns (6.71 GB/s) | 0.11x (0.11..0.11) | **LOSS** |
| 16384 | 20.91 us (0.78 GB/s) | 1526.9 ns (10.73 GB/s) | 0.07x (0.07..0.07) | **LOSS** | 1574.1 ns (10.41 GB/s) | 0.08x (0.07..0.08) | **LOSS** |

### aes128-gcm@openssh.com: open

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 160.7 ns (0.40 GB/s) | 69.1 ns (0.93 GB/s) | 0.43x (0.42..0.43) | **LOSS** | 59.3 ns (1.08 GB/s) | 0.37x (0.36..0.38) | **LOSS** |
| 1024 | 1431.4 ns (0.72 GB/s) | 156.8 ns (6.53 GB/s) | 0.11x (0.11..0.11) | **LOSS** | 137.2 ns (7.47 GB/s) | 0.10x (0.10..0.10) | **LOSS** |
| 16384 | 20.83 us (0.79 GB/s) | 1723.4 ns (9.51 GB/s) | 0.08x (0.08..0.08) | **LOSS** | 1400.6 ns (11.70 GB/s) | 0.07x (0.07..0.07) | **LOSS** |

### Parsing

| Row | clever-ssh | russh 0.65.4 | ratio (min..max) |  | OpenSSH 10.6p2 | ratio (min..max) |  |
|---|---:|---:|---:|---|---:|---:|---|
| kexinit+negotiate | 232.7 ns | 2188.0 ns | 9.43x (9.27..9.73) | WIN | 1657.1 ns | 7.10x (7.00..7.53) | WIN |
| channel-data-1024 | 2.37 ns | 39.9 ns | 16.86x (14.59..17.14) | WIN | 24.0 ns | 10.08x (8.83..10.32) | WIN |
| openssh-key-v1 | 8455.7 ns | 7830.5 ns | 0.93x (0.92..0.94) | **LOSS** | 2719.7 ns | 0.32x (0.32..0.33) | **LOSS** |

### Tally

| Against | wins | ties | losses |
|---|---:|---:|---:|
| russh 0.65.4 | 16 | 0 | 10 |
| OpenSSH 10.6p2 | 16 | 0 | 10 |
| total | 32 | 0 | 20 |
