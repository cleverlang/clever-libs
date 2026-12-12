# clever-passwd

Password strength estimation that gives **zxcvbn's exact answer**, plus unbiased EFF
passphrases, in pure CleverLang (C, LLVM wasm and Clever's own `--direct` wasm). It is meant to
replace the zxcvbn JavaScript in clevertools' password tools.

- **Estimator.** A re-implementation of zxcvbn 4.4.2 (Dropbox, MIT). It has the dictionary
  matcher (six frequency lists and user inputs, plain, reversed and l33t), spatial patterns on
  qwerty, dvorak, keypad and mac keypad, repeats (the base is estimated recursively), sequences,
  dates, recent-year regex, bruteforce, the minimum-guesses dynamic program, `guesses`,
  `guesses_log10`, score 0–4, the four crack-time scenarios with display strings, and feedback.
  Every floating-point operation is zxcvbn's, done in the same order with the same rounding
  (soft IEEE doubles, `src/sf.clvr`). So the guesses are **zxcvbn's bits**, not just close
  values. On 100,000 differential passwords every field of the result object is identical
  (see Tests).
- **Passphrases** over the EFF large (7,776 words) or short (1,296 words) dice list, using
  random bytes from the caller. Rejection sampling avoids modulo bias, and the laws prove the
  map is a bijection.
- **No allocation.** The caller provides the workspace (`clever_passwd_ws_size()`, about 1 MiB)
  and the result buffer. Every export is `@noabort(strict)` and proven. There is no `unsafe`,
  and the wasm has no imports.
- **Speed (Node 24, V8, LLVM wasm).** The full JavaScript result object costs 3–7 µs per
  short password, against 54–440 µs for zxcvbn: 19–87x faster. On 60–200-unit passwords it is
  376x faster (1 ms against 370 ms), because zxcvbn's l33t enumeration explodes there. The
  direct wasm is 10–218x faster. See BENCHMARKS.md.

## JavaScript

```js
import { createPasswd } from "clever-passwd/js/clever_passwd.mjs";

const zx = await createPasswd({
  wasm: await (await fetch("clever_passwd.wasm")).arrayBuffer(),   // or clever_passwd.direct.wasm
  lists: await (await fetch("clever_passwd_lists.txt")).text(),     // 387 KB gzipped; the trie is
});                                                                 // built in ~30 ms
// or: dict: <bytes of clever_passwd_dict.bin> (the prebuilt trie: no build, a bigger download)

const r = zx.estimate("Tr0ub4dour&3", ["alice", "alice@example.com"]);
// r: { password, guesses, guesses_log10, score, sequence, crack_times_seconds,
//      crack_times_display, feedback: { warning, suggestions }, calc_time } as zxcvbn(pw, user)

zx.passphrase({ words: 6, list: "large", sep: "-", caps: false, digit: false });
// "unsoiled-pliable-skating-..." (random bytes from crypto.getRandomValues; or pass your own
// random(n) as the second argument)
```

`estimate` returns zxcvbn 4.4.2's result object, field for field. There are two differences.
A repeat match's `base_matches` is `[]`, because the core reports the base's guesses but not
its match list. Passwords are analysed up to 256 UTF-16 units (zxcvbn has no limit). Feedback
and crack-time strings are zxcvbn's English ones, chosen from codes the core returns, so other
languages need only a different string table.

**Relation to @zxcvbn-ts.** clevertools currently uses `@zxcvbn-ts/core` with the
`language-common` and `language-en` packages. The oracle here is the original `zxcvbn` 4.4.2,
which was the package available in the benchmark harness. @zxcvbn-ts is a TypeScript
rewrite of the same algorithm and data family. Its later versions changed matchers, lists and
l33t handling, so its scores can differ from zxcvbn 4.4.2's on some passwords. No @zxcvbn-ts
comparison was run (it is not installed here). Swapping this package into clevertools gives
the zxcvbn 4.4.2 answers.

## C ABI (dist/clever_passwd.h)

| export | |
|---|---|
| `clever_passwd_ws_size()`, `clever_passwd_out_size()` | the workspace and result sizes (fixed) |
| `clever_passwd_dict_ok(dict)` | is `dict` a trie in this package's format? |
| `clever_passwd_estimate(out, pw, lower, user, dict, ref_year, ws)` | 0, or an error code |
| `clever_passwd_dict_build_ws_size(len)`, `clever_passwd_dict_build_bound(len)` | sizes for building the trie from the lists' text |
| `clever_passwd_dict_build(dict, text, ws)` | the trie's size, or 2^63 \| error |
| `clever_passwd_passphrase_bound(n)` | the most bytes a passphrase of `n` words takes |
| `clever_passwd_passphrase(out, rnd, n, list, sep, flags)` | its length, or 2^63 \| error |

The buffers are `(pointer, length)` pairs.

- **`pw`:** the password as UTF-16LE code units.
- **`lower`:** each unit's lower case, or empty for ASCII lower-casing. JavaScript passes
  `toLowerCase()`.
- **`user`:** zxcvbn's `user_inputs`, lower-cased. Each input is a U16 length followed by its
  units. At most 256 inputs and 4,096 units in total; more returns error 5 (zxcvbn has no
  limit, so trim the list before calling).
- **`ref_year`:** zxcvbn's reference year (`new Date().getFullYear()`).

The result layout is documented at the top of `src/report.clvr`. It holds the score, guesses
(F64), crack times, warning and suggestion codes, and the optimal match sequence. The error
codes are listed at the end of `src/ws.clvr`:

| code | meaning |
|---|---|
| 1 | workspace too small |
| 2 | result too small |
| 3 | not a dictionary |
| 4 | more candidate matches than the workspace holds (never seen in testing) |
| 5 | bad argument, including more than 256 user inputs or 4,096 user-input units |
| 6 | out of random bytes (call again with more) |

Passphrase `list` is 0 for large and 1 for short. `sep` is a byte, or 256 for none. `flags` is
1 to capitalise and 2 to append a digit.

## Data

`dist/clever_passwd_lists.txt` holds zxcvbn's six lists as text. That is 793 KB (387 KB
gzipped), about zxcvbn's own data. `clever_passwd_dict_build` turns it into the 1.4 MB trie
that the matcher walks, and the gate checks that this trie is byte for byte
`dist/clever_passwd_dict.bin`. `tools/gen.mjs` regenerates the lists, the trie and
`src/tables.clvr` from the zxcvbn npm package and `data/`. The tables cover keyboard graphs,
V8's `Math.pow` and factorial doubles, and the EFF lists. Attribution and licences are in
`licenses/`: zxcvbn is MIT, and the EFF lists are CC BY 3.0 US.

## Proofs

Every export is `@noabort(strict)`, proven by `clever prove`. `clever c --require-noabort`
leaves no trap site, and there is no `unsafe`. The laws, by file:

- **Passphrases** (`src/passphrase.clvr`), no modulo bias:
  - `large_draw_decomposes` / `large_draw_onto` (and their `short_` versions): each accepted
    16-bit draw is `q * size + word` with `q < LIMIT / size`, and every `(q, word)` is one.
    So the accepted draws map onto the words exactly `LIMIT / size` times each.
  - `digit_draw_onto` does the same for the trailing digit.
  - `limits_maximal`: the rejection limits are the largest multiples that fit.
  - `eff_tables`: the generated tables hold the lists' sizes.
- **Dynamic program** (`src/search.clvr`):
  - `dp_layout`: the triangular `(k, l)` table's rows are consecutive and disjoint.
  - `metric_monotone`: the length penalty `l!` and `10000^(l-1)` never decrease, so a longer
    sequence never beats a shorter one with the same product.
  - Score (`src/report.clvr`): `score_monotone` (the score never decreases as guesses grow)
    and `score_range`.
- **Matchers:**
  - `dmy_valid`: `map_ints_to_dmy` gives only valid day/month/year values.
  - `delta_injective`: sequence deltas.
  - `reverse_coords`: reversed matches map back inside the string.
  - `sub_set_get`: l33t tables set and read back.
- **Layout and arithmetic:**
  - `ws_layout`, `build_sizes`: workspace and trie sizes.
  - `pack_never_nan`: the soft-float rounding never makes a NaN.
- **Tested, not proven** (six laws): six closed laws about the soft doubles (exactness of
  integer conversion, `Math.round` ties, the factorial and power tables, Pascal's rule,
  bruteforce above every floor). `proof by decide` panics or does not finish on them
  (docs/COMPILER_ISSUES.md, issue 5). The gate evaluates each with `clever test` and they are
  listed in `tests/tested_laws.txt`. `tests/c/sfcheck.c` also checks the soft doubles bit for
  bit against the hardware.

## Tests

`tests/run.sh` is the gate (run it as `tools/heavy.sh tests/run.sh`, about three minutes). It
checks:

1. The obligations above.
2. The soft doubles against hardware doubles (2,000,000 operand pairs).
3. Both wasm builds validate and have no imports.
4. **The differential test against zxcvbn 4.4.2** (`tests/diff.mjs`): 20,000 passwords on the
   LLVM wasm and 3,000 on the direct wasm. Every field of every result must be identical:
   guesses bit for bit, score, crack times, display strings, feedback, and every sequence
   match's pattern, token, rank, dictionary, l33t sub, variations and so on.
5. The C build against zxcvbn's guesses, natively and under ASan/UBSan, with the error paths
   and a corrupted dictionary.
6. The trie built from text equals the prebuilt one, and malformed lists are refused.
7. The passphrase generator against an independent JavaScript reading, plus a chi-square
   uniformity check.
8. `dist/` regenerates byte for byte.

`tests/campaign.sh` is the 100,000-password campaign. The first half starts with zxcvbn's top
10,000 passwords verbatim. The generated passwords cover common passwords and their mutations,
words, names, years, dates, l33t, reversed words, keyboard walks, repeats, sequences, random
strings up to 256 units, Unicode (U+0130, surrogate pairs, line terminators) and user inputs.
Result (commit `1645132`): **100,000 / 100,000 identical in every field, 100.000% score
agreement.** Four generated passwords were over 256 units. They were compared field by field
on the 256 units the core analyses, and their scores also equal zxcvbn's on the whole password.
An earlier run of the campaign found one real difference, a l33t `matched_word` after U+0130,
which is now fixed.

Needs: clang (Homebrew LLVM for wasm), node, python3, and zxcvbn 4.4.2 (`ZXCVBN_DIR`, which
defaults to the bench harness's `rivals/`).

## Files

- `src/`: the package (`api.clvr` exports; `ws`, `dict`, `l33t`, `patterns`, `guess`, `sf`,
  `search`, `report`, `build`, `passphrase`; `tables.clvr` generated).
- `js/clever_passwd.mjs`: the JavaScript wrapper.
- `dist/`: C, header, both wasm builds, the lists and the trie (`tools/dist.sh`).
- `tests/`, `tools/`, `docs/COMPILER_ISSUES.md`, `BENCHMARKS.md`.
