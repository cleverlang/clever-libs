# clever-pq (Python)

A CPython extension for **clever-pq**: formally verified, constant-time FIPS 205 **SLH-DSA**
(all 12 parameter sets), FIPS 203 **ML-KEM** (768/1024) and FIPS 204 **ML-DSA** (44/65/87).

The extension compiles the single-file C amalgamation `dist/clever_pq.c` with the system C
compiler (`-O3`). It has **no runtime dependencies** beyond the standard library, and
`setuptools` is needed only at build time (pip fetches it automatically). You don't need the
Clever compiler or any other toolchain.

```sh
pip install ./bindings/python
```

```python
import clever_pq
from clever_pq import PreHash

p = clever_pq.SLH_DSA_SHA2_128F            # or clever_pq.slh_dsa("SLH-DSA-SHA2-128f")
pk, sk = p.keygen()                        # os.urandom seeds
sig = p.sign(sk, b"msg", b"ctx")           # hedged with os.urandom by default
assert p.verify(pk, b"msg", sig, b"ctx")

p.sign(sk, b"msg", deterministic=True)     # FIPS 205 deterministic variant
p.sign(sk, b"msg", addrnd=bytes(16))       # explicit opt_rand (KATs)
p.sign_hardened(sk, b"msg")                # fault-checked; raises FaultDetectedError
sig = p.sign_prehash(sk, b"msg", PreHash.SHA2_256)   # or "SHA2-256", or 1
assert p.verify_prehash(pk, b"msg", sig, "SHA2-256")
p.sign_internal(sk, b"raw"); p.verify_internal(pk, b"raw", ...)

# Module-level shortcuts take a parameter-set name.
pk, sk = clever_pq.keygen("SLH-DSA-SHAKE-256s")
sig = clever_pq.sign("shake_256s", sk, b"msg")
clever_pq.verify("shake_256s", pk, b"msg", sig)

# ML-KEM / ML-DSA
ek, dk = clever_pq.ML_KEM_768.keygen()
ct, ss = clever_pq.ML_KEM_768.encaps(ek)
assert clever_pq.ML_KEM_768.decaps(dk, ct) == ss
pk, sk = clever_pq.ML_DSA_65.keygen()
assert clever_pq.ML_DSA_65.verify(pk, b"m", clever_pq.ML_DSA_65.sign(sk, b"m"))
```

- Inputs can be any bytes-like object (`bytes`, `bytearray`, `memoryview`).
- `verify*` returns `False` for any invalid or malformed input. Signing raises `ValueError` for
  bad lengths or a context over 255 bytes.
- The C layer checks every length itself, because a violated ABI precondition would trap the
  interpreter.
- The GIL is released around every C call, so threads sign and verify in parallel.
- `clever_pq.available()` lists the compiled-in families. Calling a missing one raises a
  `RuntimeError` that explains how to rebuild.

## Build configuration

| Variable | Meaning |
|---|---|
| `CLEVER_PQ_C` | C source(s), `os.pathsep`-separated. Default: `../../dist/clever_pq.c` |
| `CLEVER_PQ_H` | matching header(s), scanned to detect which families to compile in. Default: each source with `.h` |
| `CLEVER_PQ_NATIVE=1` | add `-mcpu=native` / `-march=native` |

`setup.py` copies the chosen sources into `vendor/` (setuptools rejects absolute paths). That
copy also makes an sdist built from the repository self-contained. The `build/` directory is
cleared whenever the sources, families or flags change.

## Testing

```sh
python3 -m venv .venv
.venv/bin/pip install .

cd tests && ../.venv/bin/python -m unittest -v
```

The tests use only `unittest`. They cover round trip, tamper rejection, deterministic, hedged,
hardened, internal and pre-hash signing, edge cases and threads for all 12 SLH-DSA sets. ACVP
coverage is every keyGen and sigVer case plus one sigGen case per test group, read from
`<repo>/tests/vectors` (override with `CLEVER_PQ_VECTORS`). ML-KEM/ML-DSA tests run when those
families are compiled in.
