# rscrypto 0.14.0 comparison (Apple M5 Max and AMD EPYC Zen 5)

Same paired method as `bench/c/bench_pq.c` (15 alternating rounds, medians), with rscrypto and
clever-pq's prepared-key API added. Before timing, every rscrypto output and every clever-pq
prepared output is checked byte for byte against plain clever-pq, and every verify path must
reject a signature with one flipped byte.

```bash
tools/heavy.sh bench/rscrypto/build.sh     # one staticlib: bench/rust oracles + rscrypto (rsc.rs)
clang -O3 -mcpu=native -w -I include -I bench/rust -I bench/c \
  -I "$OSSL_PREFIX/include" -I "$OQS_PREFIX/include" \
  bench/rscrypto/bench_pq_rscrypto.c out/dist/clever_pq.c out/rscrypto-combo/target/release/librust_pq.a \
  -L"$OSSL_PREFIX/lib" -lcrypto -L"$OQS_PREFIX/lib" -loqs \
  -Wl,-rpath,"$OSSL_PREFIX/lib" -Wl,-rpath,"$OQS_PREFIX/lib" -o out/bench/bench_pq_rscrypto
tools/heavy.sh out/bench/bench_pq_rscrypto 15
```

`build.sh` copies `bench/rust` into `out/rscrypto-combo`, adds `rsc.rs` and builds one staticlib
from `Cargo.toml.combined` with the pinned `Cargo.lock`, so the two Rust runtimes don't clash.

Columns:
- `rscrypto`: keys parsed from FIPS bytes in every call. rscrypto validates the key on import,
  which for an ML-DSA secret key recomputes the public key, so this column overstates its cost.
- `rscrypto-typed`: typed keys parsed once outside the loop, then plain operations. This is its
  default usage.
- `rscrypto-prep`: rscrypto's prepared keys (matrix and NTT forms cached once per key).
- `Clever-prep`: clever-pq's prepared keys (`pq_*_prepare_*`, `*_prepared`), the same idea.
- `Prepare` rows: the one-time cost of preparing a key from its FIPS encoding (rscrypto's includes
  allocating its key object; clever-pq fills caller-owned buffers).
- `Exchange` rows: one full ephemeral ML-KEM exchange (keygen, receiver validates ek, encaps, decaps).

Results: `bench/results/rscrypto-prepared-{m5,zen5}-15r.txt` (ML-KEM / ML-DSA) and
`bench/results/rscrypto-slhdsa-{m5,zen5}-9r.txt` (SLH-DSA, `bench_slh_rscrypto.c`). On Zen 5, build with
`-march=native` and run under `taskset -c 2`. rscrypto's SLH-DSA
signer has no fault self-checks; clever-pq's rows are its shipped hardened signer.
