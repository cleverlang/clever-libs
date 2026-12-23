# PROGRESS: perf/c2-lib-passcheck (crypto/passcheck)

Sprint started 23 December 2026, 23:11 (+04).

**Scope note.** The brief names Argon2id / scrypt / PBKDF2, BLAKE2b mixing and constant-time
verification. `crypto/passcheck` holds none of these: it is a zxcvbn-compatible strength estimator
and an EFF passphrase generator. The work here is on the strength scoring.

## Numbers

µs per password on one pinned Zen 5 core (clang 23, `-O3 -march=x86-64-v3`), the build of the second commit.
**The later commits have no confirmed Zen 5 time** (lock contention); one lone reading of the third gave 1.61 µs on `common`,
slower than the 1.27 below, so this needs a repeat:

| set | before | after | speed-up | Rust zxcvbn 3.1.2 | Rust / after |
|---|---:|---:|---:|---:|---:|
| common | 3.12 | 1.27 | 2.46x | 24.5 | 19x |
| typical | 7.16 | 3.08 | 2.32x | 75.2 | 24x |
| random | 5.01 | 2.16 | 2.32x | 87.0 | 40x |
| long | 799 | 207 | 3.86x | 13,107 | 63x |

Retired instructions per password on the M5 Max, baseline `bad5ac5` against the last commit:

| set | before | after | ratio |
|---|---:|---:|---:|
| common | 31,619 | 12,274 | 2.58x |
| typical | 69,193 | 26,093 | 2.65x |
| random | 58,061 | 19,454 | 2.98x |
| long (first 40) | 7,700,887 | 1,814,633 | 4.24x |

Wasm through the JavaScript wrapper, typical set, same Zen 5 core: LLVM 13.78 to 8.24 µs, direct 22.70 to 10.49 µs.

Every output byte is the same as before on every set (hash over the whole result buffer): the
last commit on arm64, the second commit also on x86-64.

**Compatibility.** The prebuilt dictionary is format 2 (2.1 MB, was 1.4 MB): one from an earlier
build is refused with `ERR_DICT` and has to be replaced together with the wasm or C build.

## Commits

| commit | what |
|---|---|
| `7f11d3d` | perf(crypto/passcheck): prune the sequence search and drop repeated matcher work |
| `95a610f` | perf(crypto/passcheck): one-load trie steps (dictionary format 2) and a tighter bruteforce filter |
| `3621a92` | perf(crypto/passcheck): skip matches that cannot beat one with the same start |
| `3fd71c1` | perf(crypto/passcheck): visit only extendable rows in the bruteforce update |
| `31205ee` | perf(crypto/passcheck): find l33t starts during the plain trie walk |
| `4c080b2` | perf(crypto/passcheck): stop the sibling scan at the first larger label |

## How each commit was checked

The steps of `tests/run.sh`, run as independent parts from a frozen copy of the sources:
23,000 passwords identical to zxcvbn 4.4.2 in every field (20,000 on the LLVM wasm, 3,000 on the
direct wasm), 18,206 in the native C build and 2,882 under ASan/UBSan, 2,000,000 soft-double
operand pairs against the hardware, `--require-noabort` with no trap site left, builder and
generator dictionaries byte-identical, passphrase tests, all laws (but see `add_monotone`),
`dist/` regenerated twice with the same bytes. `tests/run.sh` itself was not run in one piece. zxcvbn's own results were kept on disk between runs (same seeds).

- **`add_monotone` (sf.clvr) needs about 51 s of solver CPU** and `clever prove` stops the solver
  after 60 s of wall time, so on this loaded machine (load average 150-280) it timed out, also on the
  untouched sources. The same CNF was solved with the same solver and flags without the limit, and
  the certificate checked by `clever kernel check`. The law and the code it covers are unchanged.
- One new law, `ch_letters`, is tested (`clever test`, complete: it has no free variables), not
  proven: the kernel evaluation did not finish in 4 minutes here. `adj_graphs` and `nck_sum_exact` (new) are tested too.

## Tried and dropped

- Insertion sort on packed (j, i, index) keys plus an 8-label byte search in the trie: +1.5 to 2%
  instructions.
- Rejecting on the product before the soft add in `dpUpdate`: +1% on long passwords.
- Reusing the typed-array views in the JavaScript wrapper and skipping its lower-casing for ASCII:
  no measurable difference.
- The branchless rounding inside `sfPack` itself: 1.5% faster, but `add_monotone` then took 67 s of
  solver CPU, over the 60 s limit. Only `sfMul` uses it (law `pack_mul_same`).

## Next

- The trie walks are about 20% of a typical password; the l33t start search about 10%.
- `sfLog10` (53 squarings) is about 4% of a common password; changing it changes the last bits of
  the core's own log10 field.
- Long passwords: about half is the search (`dpUpdate`, `bruteUpdate`).
