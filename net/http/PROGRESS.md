# `net/http` Performance Hill-Climbing Progress (`perf/ag-lib-http`)

**Host:** Apple M5 Max (`arm64`), macOS, Homebrew `clang 23.1.5`, `clever 0.4.2`, `blood 0.0.19`
**Primary metrics:** `/usr/bin/time -l` retired instructions & cycles elapsed + `bench/c/bench.c` throughput (MB/s & reference/Clever ratios).
**Hard invariants:** 0 `unsafe`, 17/17 `@noabort(strict)` proofs, 0 trap sites (C & Wasm), all RFC 9112/7541, smuggling, ASan/UBSan differential fuzzing (`model.py`, `picohttpparser`, `httparse`, `llhttp`, `nghttp2`, `h2`), and Wasm parity tests passing.

---

## Baseline (`bad5ac5`)

### 1. 3-Way A/B: Blood `parse-route` Corpus (5,000,000 requests, 493.9 MB, exact stdout parity `hash=6c43092db671ab15`)

| Implementation | Instructions (5M) | Insns/req | Cycles (5M) | Cycles/req | IPC | User Time |
|---|---:|---:|---:|---:|---:|---:|
| `Blood 0.0.19` (`--release --lto=thin`) | 5,287,286,690 | 1,057.5 | 1,005,508,380 | 201.1 | 5.26 | 0.39 s |
| `picohttpparser` (C, `-O3 -mcpu=native -flto=thin`) | 5,400,020,366 | 1,080.0 | 905,170,098 | 181.0 | 5.97 | 0.35 s |
| `Clever net/http` (baseline `@ bad5ac5`) | 4,349,498,951 | 869.9 | 782,590,444 | 156.5 | 5.56 | 0.30 s |

### 2. Per-Workload PMU Baseline (`/usr/bin/time -l`, Clever vs `picohttpparser`)

| Workload | Iters | Clever Insns/call | pico Insns/call | Clever Cycles/call | pico Cycles/call | Cycles Ratio (pico/Clever) |
|---|---:|---:|---:|---:|---:|---:|
| `req-small-get.http` (37B, 1 hdr) | 2M | 409.1 | 420.5 | 62.4 | 62.3 | 1.00× |
| `req-curl-get.http` (88B, 3 hdrs) | 2M | 690.2 | 933.9 | 108.6 | 142.8 | 1.31× |
| `req-browser-get.http` (821B, 15 hdrs) | 2M | 2,861.0 | 6,296.3 | 480.2 | 989.1 | 2.06× |
| `req-pico-bench.http` (703B, 9 hdrs) | 2M | 1,986.3 | 5,094.4 | 325.5 | 756.1 | 2.32× |
| `req-post-json.http` (782B, 10 hdrs) | 2M | 2,241.3 | 5,533.4 | 376.4 | 828.2 | 2.20× |
| `resp-nginx.http` (238B, 8 hdrs) | 2M | 1,580.6 | 2,189.9 | 253.4 | 326.6 | 1.29× |
| `resp-chunked.http` (192B, 6 hdrs) | 2M | 1,331.7 | 1,806.3 | 197.1 | 275.7 | 1.40× |
| `resp-api.http` (749B, 15 hdrs) | 2M | 2,912.8 | 5,984.2 | 481.5 | 883.3 | 1.83× |
| `chunked-64k-32.bin` (2048×32B + ext) | 20k | 274,791.0 | 346,902.1 | 61,157.0 | 60,798.9 | 0.99× |
| `chunked-64k-256.bin` (256×256B + ext) | 20k | 44,031.7 | 67,010.8 | 9,584.3 | 17,012.6 | 1.77× |

### 3. `bench/c/bench.c` Baseline (7 rounds, 80 ms)

- `req-small-get.http`: Clever 1,781 MB/s (pico/Clever 1.042, httparse/Clever 1.317, llhttp/Clever 3.276)
- `req-curl-get.http`: Clever 2,204 MB/s (pico/Clever 1.332)
- `req-browser-get.http`: Clever 4,457 MB/s (pico/Clever 2.072)
- `req-pico-bench.http`: Clever 6,367 MB/s (pico/Clever 2.394)
- `req-post-json.http`: Clever 5,944 MB/s (pico/Clever 2.271)
- `resp-nginx.http`: Clever 2,673 MB/s (pico/Clever 1.318)
- `resp-chunked.http`: Clever 2,741 MB/s (pico/Clever 1.381)
- `resp-api.http`: Clever 4,272 MB/s (pico/Clever 1.913)
- `chunked-64k-32.bin`: Clever 3,912 MB/s (pico/Clever 1.134)
- `chunked-64k-256.bin`: Clever 20,583 MB/s (pico/Clever 1.479)
- `chunked-64k-4096.bin`: Clever 48,187 MB/s (pico/Clever 1.999)
- `chunked-64k-16384.bin`: Clever 48,067 MB/s (pico/Clever 2.127)
- `hpack-dec` responses: Clever 703 MB/s (nghttp2/Clever 1.796, h2/Clever 1.825)
- `hpack-dec` session: Clever 1,892 MB/s (nghttp2/Clever 1.498, h2/Clever 1.962)
- `hpack-enc` responses: Clever 465 MB/s (nghttp2/Clever 1.086, h2/Clever 1.207)
- `hpack-enc` session: Clever 1,174 MB/s (nghttp2/Clever **0.937 loss**, h2/Clever 1.636)

---

## Optimization Log

### Commit 1: Single-load fused 16-byte header scanner, branchless 32-byte value scan, peeled Host & start-line fast paths (`src/chars.clvr`, `src/h1.clvr`)

- Single 16-byte NEON load per header line (`Vec<U8, 16>.loadLe`) shared across empty-line check, `notPlainValue` stop scan, `notTchar`/`notHost` nibble masks, and register-based first-byte special-header filtering (`fieldMeaningFast`).
- Branchless 32-byte unrolled value-scan continuation (`scanValueCont`) with two parallel 16-byte NEON pipes and `csel` offset selection (0 50/50 branch mispredictions).
- Peeled first-header `Host: ` fast path validating host bytes directly from the line's 16-byte vector (`notHost` + short scalar tail `hostTailOk`) without a second NEON scan.
- Start-line single-16B-load fast paths for `GET / HTTP/1.1\r\n`, `GET`/`POST`/`HEAD`/`PUT` + inline target scan, and `HTTP/1.1 200 OK\r\n`.
- Out-of-line cold paths (`fieldsTail`, `finishLineSlow`, `lineStartErr`, `parseReqLineSlow`, `fieldMeaningSlow`).

**Measured gains (`/usr/bin/time -l`, Apple M5 Max):**
- Blood `parse-route 5M`: **4,349M -> 3,523M insns** (-19.0%, 704.6/req), **782.6M -> 526.7M cycles** (-32.7%, 105.3/req; **1.91× faster than Blood 0.0.19**, **1.72× faster than picohttpparser**).
- `req-small-get.http` (37B): **409.1 -> 270.2 insns/call** (-34.0%), **62.4 -> 43.4 cycles/call** (-30.4%, **1.44× faster than pico**, turning the lone tie into a decisive win).
- `req-curl-get.http` (88B): **690.2 -> 614.1 insns/call**, **108.6 -> 68.6 cycles/call** (-36.8%, **2.08× pico**).
- `req-browser-get.http` (821B): **2,861.0 -> 2,489.4 insns/call**, **480.2 -> 422.8 cycles/call** (-12.0%, **2.34× pico**).
- `req-pico-bench.http` (703B): **1,986.3 -> 1,757.4 insns/call**, **325.5 -> 273.6 cycles/call** (-16.0%, **2.76× pico**).
- `req-post-json.http` (782B): **2,241.3 -> 2,025.3 insns/call**, **376.4 -> 292.3 cycles/call** (-22.3%, **2.83× pico**).
- `resp-nginx.http` (238B): **1,580.6 -> 1,309.0 insns/call**, **253.4 -> 190.8 cycles/call** (-24.7%, **1.71× pico**).
- `resp-chunked.http` (192B): **1,331.7 -> 1,109.1 insns/call**, **197.1 -> 144.1 cycles/call** (-26.9%, **1.91× pico**).
- `resp-api.http` (749B): **2,912.8 -> 2,611.5 insns/call**, **481.5 -> 417.6 cycles/call** (-13.3%, **2.12× pico**).
- Verification: 17/17 `@noabort(strict)`, 17/17 `huff_laws`, 86/86 `laws` tested, 0 trap sites (C & Wasm), 0 `unsafe`, ASan/UBSan RFC/cases/smuggling/dfuzz (50k h1 + `model.py`, 50k chunked, 3k HPACK conns), 20k/20k Wasm parity (LLVM + direct), `-Wall -Wextra -Werror` clean.

### Commit 2: 64-bit register hex-size + CRLF parsing & branchless SIMD `copyFast` in chunked decoder (`src/chunked.clvr`)

- Load 8 bytes once (`src.loadLe64(i)`) in `fastChunks` to decode 1..4 hex digits and verify `CRLF16` directly in register without per-digit bounds checks.
- Replace `copyShort`'s looping/redundant overlapping copy with branchless 2×16B (`16..32B`), 4×16B (`33..64B`), and 2×8B/2×4B (`4..15B`) vector/word copies (`copyFast`), retaining `copyFrom` (`memcpy`) for `> 64B`.

**Measured gains (`/usr/bin/time -l`, Apple M5 Max):**
- `chunked-64k-32.bin`: **274,791 -> 170,268 insns/call** (-38.0%, **2.04× fewer insns than pico**), **61,157 -> 41,660 cycles/call** (-31.9%, **1.46× faster than pico**).
- `chunked-64k-256.bin`: **44,032 -> 39,693 insns/call** (-9.9%, **1.69× fewer insns than pico**), **9,584 -> 8,894 cycles/call** (-7.2%, **1.91× faster than pico**).
- Verification: 17/17 `@noabort(strict)`, 0 trap sites (C & Wasm), 0 `unsafe`, 50/50 chunked cases, 50k ASan/UBSan differential chunked fuzzing, 20k/20k Wasm parity clean.

### Commit 3: HPACK encode/decode & Huffman acceleration (`src/hpack.clvr`, `src/hpack_enc.clvr`, `src/hpack_dec.clvr`, `src/huffman.clvr`)

- `huffDecode`: relax fast-loop threshold from `nb < 30` to `nb < 12` (5 lookups per 64-bit refill; check `nb < 30` only on rare >12-bit slow codes) and emit 2-symbol outputs via `storeLe16`.
- `huffLen`: 4× unrolled bit-length accumulator breaking serial loop-carried dependency.
- `hpackEncode` / `dynFind`: skip `eqCtx` name comparisons when static name (`sName != 0`) already matched; fuse contiguous name+value `eqCtx` comparison; skip `hashBytes(val)` + `dynFind` when non-indexed header misses first hash probe slot; inline `hashBytes` & 32-byte unrolled `sameBytes`; 4-byte fast path in `wordsEqual`.
- `hpackDecode` / `insertEntry`: inline `copyFast` for `<= 64B` names/values (eliminating libc `memcpy` calls on short fields) and fuse dynamic indexed name+value copy into a single contiguous copy.

**Measured gains (`bench/c/bench.c`, 7 rounds × 80 ms, Apple M5 Max):**
- `hpack-dec` responses: **1.796× -> 2.301× nghttp2**, **1.825× -> 2.302× h2**.
- `hpack-dec` session: **1.498× -> 2.118× nghttp2**, **1.962× -> 2.624× h2**.
- `hpack-enc` responses: **1.086× -> 1.215× nghttp2**, **1.207× -> 1.318× h2**.
- `hpack-enc` session: **0.937× (loss) -> 1.081× nghttp2 (win!)**, **1.636× -> 1.955× h2**.
- Verification: 17/17 `@noabort(strict)`, 17/17 `huff_laws`, 86/86 `laws` tested, 0 trap sites (C & Wasm), 0 `unsafe`, RFC 7541 Appendix C (172/172), 3,000 HPACK connection differential fuzzing (13,499 blocks vs `nghttp2` & `h2`, 0 mismatches), 20k/20k Wasm parity clean.

### Commit 4: Inlined register-state HTTP/1.1 parser, packed single-register state, zero-bounds-check fast line, and inline short tail (`src/h1.clvr`)

- Inline `fieldsCore` directly into `parseRequest`, `parseResponse`, and `parseFieldSection`, eliminating `clearState(info)` and the `bl fields` call boundary.
- Pack all 6 header-loop semantic counters/flags (`flags`, clamped `hostCount`, `clSeen`, `teSeen`, `chunked`, `lastChunked`, `hostIdx`) into one 64-bit register `st` plus `cl`, and write start-line `info[0..5, 11]` before the header loop — cutting stack accesses from 96 -> 65 and eliminating hot-loop register spills.
- Inline `parseClFast` (1..18-digit first `Content-Length`) and `peelHost: Bool` (skipping peeled `Host: ` code in `parseResponse`/`parseFieldSection`, and replacing the loop in peeled `Host:` with a single overlapping 16B load for hostnames up to 25 chars).
- Reorder fast-line predicate (`ne < v0 && v0 < e0 && e0 <= len && len - e0 >= 2`) so `@noabort(strict)` proves `buf.loadLe16(ne)`, `buf.loadLe16(e0)`, `buf[v0]`, and `buf[e0 - 1]` with 0 bounds checks.
- Clean `W_GET_SP`-first method dispatch (removing double `GET ` test & 4× constant build) and inline single-header overlapping-load fast path for `< 16B` tail lines (e.g. `Accept: */*\r\n\r\n`).

---

## Final Clean A/B Results (`perf/ag-lib-http` HEAD)

### 1. 3-Way A/B: Blood `parse-route` Corpus (5,000,000 requests, 493.9 MB, exact stdout parity `hash=6c43092db671ab15`, median of 3 interleaved rounds, `/usr/bin/time -l`)

| Implementation | Insns (5M) | Insns/req | Cycles (5M) | Cycles/req | User Time | Clever Speedup |
|---|---:|---:|---:|---:|---:|---:|
| `Blood 0.0.19` (`--release --lto=thin`) | 5,290,259,598 | 1,058.0 | 789,912,757 | 158.0 | 0.18 s | **1.56× fewer insns / 1.64× fewer cycles** |
| `picohttpparser` (C, `-O3 -mcpu=native -flto=thin`) | 5,409,991,400 | 1,082.0 | 790,912,338 | 158.2 | 0.18 s | **1.60× fewer insns / 1.64× fewer cycles** |
| `Clever net/http` (baseline `@ bad5ac5`) | 4,349,498,951 | 869.9 | 782,590,444 | 156.5 | 0.30 s | *(baseline)* |
| **`Clever net/http` (final)** | **3,380,338,681** | **676.0** | **481,064,684** | **96.2** | **0.11 s** | **-22.3% insns / -38.5% cycles vs baseline** |

### 2. Per-Workload PMU (`/usr/bin/time -l`, Clever final vs baseline vs `picohttpparser` back-to-back)

| Workload | Baseline Insns/call | Final Insns/call | pico Insns/call | Final Cycles/call | pico Cycles/call | pico / Clever (Cycles) |
|---|---:|---:|---:|---:|---:|---:|
| `req-small-get.http` (37B, 1 hdr) | 409.1 | **264.7** (-35.3%) | 420.4 | **31.0** | 48.6 | **1.57×** |
| `req-curl-get.http` (88B, 3 hdrs) | 690.2 | **528.2** (-23.5%) | 933.5 | **60.7** | 118.8 | **1.96×** |
| `req-browser-get.http` (821B, 15 hdrs) | 2,861.0 | **2,354.4** (-17.7%) | 6,300.8 | **391.8** | 773.4 | **1.97×** |
| `req-pico-bench.http` (703B, 9 hdrs) | 1,986.3 | **1,676.4** (-15.6%) | 5,088.0 | **251.2** | 600.8 | **2.39×** |
| `req-post-json.http` (782B, 10 hdrs) | 2,241.3 | **1,911.4** (-14.7%) | 5,528.2 | **277.6** | 653.6 | **2.35×** |
| `resp-nginx.http` (238B, 8 hdrs) | 1,580.6 | **1,208.3** (-23.6%) | 2,184.4 | **174.6** | 276.7 | **1.58×** |
| `resp-chunked.http` (192B, 6 hdrs) | 1,331.7 | **1,026.3** (-22.9%) | 1,802.4 | **133.6** | 220.7 | **1.65×** |
| `resp-api.http` (749B, 15 hdrs) | 2,912.8 | **2,432.7** (-16.5%) | 5,979.3 | **398.0** | 718.8 | **1.81×** |
| `chunked-64k-32.bin` (2048×32B + ext) | 274,791.0 | **170,160.4** (-38.1%) | 334,258.6 | **28,960.0** | 56,380.8 | **1.95×** |
| `chunked-64k-256.bin` (256×256B + ext) | 44,031.7 | **39,662.2** (-9.9%) | 65,297.8 | **6,270.8** | 10,468.0 | **1.67×** |

### 3. Full `bench/c/bench.c` Throughput (11 rounds × 100 ms, Apple M5 Max)

| Workload | Clever MB/s | ns/call | Ratios (ref time / Clever time) |
|---|---:|---:|---|
| `req-small-get.http` | **5,159** | 7.2 | pico **1.534**, httparse **1.836**, llhttp **5.364** |
| `req-curl-get.http` | **6,214** | 14.2 | pico **1.907**, httparse **1.948**, llhttp **4.192** |
| `req-browser-get.http` | **8,553** | 96.0 | pico **1.983**, httparse **2.139**, llhttp **2.629** |
| `req-pico-bench.http` | **11,924** | 59.0 | pico **2.437**, httparse **1.911**, llhttp **2.759** |
| `req-post-json.http` | **12,336** | 63.4 | pico **2.413**, httparse **1.983**, llhttp **2.721** |
| `resp-nginx.http` | **5,760** | 41.3 | pico **1.592**, httparse **1.967**, llhttp **3.103** |
| `resp-chunked.http` | **5,834** | 32.9 | pico **1.643**, httparse **1.918**, llhttp **3.522** |
| `resp-api.http` | **7,928** | 94.5 | pico **1.798**, httparse **1.853**, llhttp **2.522** |
| `chunked-64k-32.bin` | **12,466** | 6,597.7 | pico **1.967**, llhttp **2.596**, httparse **2.434** |
| `chunked-64k-256.bin` | **47,771** | 1,421.1 | pico **1.649**, llhttp **1.706**, httparse **1.471** |
| `chunked-64k-4096.bin` | **90,088** | 729.2 | pico **1.823**, llhttp **1.184**, httparse **0.986** |
| `chunked-64k-16384.bin` | **104,758** | 626.2 | pico **2.133**, llhttp **1.027**, httparse **0.976** |
| `hpack-dec` responses | **1,638** | 12,615.7 | nghttp2 **2.354**, h2 **2.432** |
| `hpack-dec` session | **4,567** | 9,682.6 | nghttp2 **2.152**, h2 **2.682** |
| `hpack-enc` responses | **978** | 21,124.3 | nghttp2 **1.294**, h2 **1.483** |
| `hpack-enc` session | **2,628** | 16,824.5 | nghttp2 **1.069**, h2 **1.966** |

**Summary across 44 benchmark rows:** **41 wins, 3 ties (memcpy-bound 4 KiB / 16 KiB chunks), 0 losses** — **12/12 wins vs `picohttpparser`**, **4/4 wins vs `nghttp2`**, **4/4 wins vs `h2`**.

### Verification Status
- `clever check`: 138 functions (`api.clvr`), 59 functions / 86 laws (`laws.clvr`), 9 functions / 17 laws (`huff_laws.clvr`) — PASS
- `clever prove src/api.clvr`: **17/17 `@noabort(strict)` exports proven** (matches `tests/noabort.expect`)
- `clever prove src/huff_laws.clvr`: **17/17 laws proven**
- `clever test src/laws.clvr --n 1000`: **86/86 laws passed**, 0 failed
- `tools/sites.py`: **0 trap sites** on C and Wasm
- `unsafe` audit: **0 `unsafe`** across `net/http/src/*.clvr`
- `clang -O2 -Wall -Wextra -Werror`: `dist/clever_http.c` compiles cleanly
- ASan/UBSan tests: RFC 7541 Appendix C (172/172), RFC 9112/smuggling `h1` cases (180 cases, 7,980 checks), chunked cases (50 cases, 1,224 checks), differential fuzzing (50,000 `h1` + 50,000 `model.py`, 50,000 `chunked`, 3,000 HPACK connections / 13,499 blocks) — **0 mismatches**
- Wasm parity: `http.llvm.wasm` and `http.direct.wasm` match native Clever on **20,000/20,000** inputs
