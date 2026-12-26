# clever-passcheck

Estimate password strength with a zxcvbn-style model or generate passphrases from EFF word lists. The estimator considers dictionary matches, substitutions, keyboard patterns, repeats, sequences and dates, then selects a low-guess match sequence. The score is an estimate, not a security guarantee.

The [core](src/api.clvr) is pure CleverLang targeting **0.5** (`feat/05-monorepo-ir` pre-release): **0 C sources and 0 `unsafe` in `src/`**. The `@noabort(strict)` exports use caller-owned buffers. The [C header](include/clever_passwd.h), native libraries (`python3 tools/ffi/ship.py crypto/passcheck`), locally built C and Wasm (`tools/dist.sh`, in `out/dist/`) and the [JavaScript wrapper](js/clever_passwd.mjs) are separate integration options.

## Score a password with a small dictionary

Create a `demo/` directory next to `clever-passcheck/`. In `demo/clever.toml`:

```toml
[package]
name = "demo"

[deps]
passwd = { path = "../clever-passcheck" }
```

In `demo/main.clvr`:

```clever
package demo
import passwd.*

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val lists = b"password\nletmein\n"
  var dict = Bytes.zeros(clever_passwd_dict_build_bound(lists.len))
  var scratch = Bytes.zeros(clever_passwd_dict_build_ws_size(lists.len))
  val n = clever_passwd_dict_build(dict, lists, scratch)
  if (n > dict.len) { return 1u8 }
  val ascii = b"letmein"
  var pw = Bytes.zeros(ascii.len * 2u64)
  for (i in 0u64 until ascii.len) { pw[i * 2u64] = ascii[i] }
  var ws = Bytes.zeros(clever_passwd_ws_size())
  var result = Bytes.zeros(clever_passwd_out_size())
  val status = clever_passwd_estimate(result, pw, b"", b"", dict.sub(0u64, n), 2026u32, ws)
  if (status != 0u64) { return 2u8 }
  out.printU64(result[60u64].toU64())
  0u8
}
```

From `demo/` on Apple Silicon macOS:

```sh
clever check main.clvr
clever c main.clvr --exe --llvm --cleverlibc --platform darwin-arm64 -o demo
./demo
```

Output: `0`, the score for this example. Build the dictionary once and reuse it. The [bundled dictionary](data/clever_passwd_dict.bin) and [frequency lists](data/clever_passwd_lists.txt) cover much more than this two-word example.

## Input and output

- `clever_passwd_estimate` takes UTF-16LE bytes, not UTF-8. Only the first 256 code units are analyzed. The example widens ASCII; use a UTF-16LE encoder for general text. Empty `lower` and `user` buffers request built-in lowercasing and no user-specific words. See the [input format](src/api.clvr) for Unicode lowercasing and user lists.
- An estimate returns zero on success. The [result layout](src/report.clvr) puts the score (0–4) at byte 60 and the truncation flag at byte 63. It also includes estimated guesses, crack-time scenarios, feedback codes and the chosen matches. See [error codes](src/ws.clvr) for workspace and input limits.
- For [passphrases](src/passphrase.clvr), supply fresh cryptographically secure random bytes. List `0` selects the large list; `1` selects the short list. Rejection sampling can exhaust the input: retry with more randomness. Unlike the estimator, dictionary building and passphrase generation return a byte length or a high-bit error.

## Verification

**25 kernel-proven laws: 21 bit-vector proofs and 4 finite data checks.** No failed proofs or vacuous guards. The proofs include unbiased draw mapping for both word lists, score bounds and monotonicity, match coordinates and workspace layout. They do not establish the quality of the caller’s random source or predict a real adversary’s guesses. Nine [soft-float and table checks](tests/tested_laws.txt) are tested separately, not counted as proofs.

From the repository root, with `clever` and `lean` on `PATH`:

```sh
clever check src/api.clvr
proofs=$(mktemp -d)
for file in src/sf.clvr src/build.clvr src/dict.clvr src/guess.clvr src/l33t.clvr \
            src/passphrase.clvr src/patterns.clvr src/report.clvr src/search.clvr src/ws.clvr; do
  clever prove "$file" -o "$proofs/${file##*/}.json" || exit 1
  clever laws "$file" --vacuity -n 32 || exit 1
done
while read -r file law reason; do
  case "$file" in src/*) clever test "$file" --law "$law" --n 32 --seed 1 || exit 1 ;; esac
done < tests/tested_laws.txt
```

## Performance

On the [recorded typical-password workload](BENCHMARKS.md), the full JavaScript result took **7.10 µs** per password with LLVM Wasm and **11.0 µs** with direct Wasm, versus **281 µs** with zxcvbn 4.4.2. These are Node medians on Apple M5 Max, not native 0.5 timings. See also the [differential harness](tests/run.sh).

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).

The [third-party notices](licenses/README.md) cover zxcvbn (MIT) and EFF word lists (CC BY 3.0 US).
