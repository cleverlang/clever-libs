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
after it are of that file. Each log's header names the SHA-256 of the `out/dist/clever_ssh.c` it timed (the first
logs' commit ids are from before the local history was tidied). The runs of 2026-11-26 time
AES-128-GCM on the AES instructions (commit 16c901a); the first two missed the load rule and were
repeated, and all three have the same tally. Short disturbances remain in every run: compare a row's
min..max.

@RUNS@

## Results
