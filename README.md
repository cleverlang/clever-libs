# clever-zstd

A Zstandard (RFC 8878) decoder written in [Clever](../cleverlang), with no `unsafe`, that
compiles to C with a libzstd-shaped C ABI and to WebAssembly (the LLVM route and Clever's
verified direct emitter). The decoder is `@noabort` on untrusted input: on every build the
compiler checks that no trap site (bounds, overflow, shift) is left in it.

Status: the decoder is complete and tested against libzstd 1.5.7. The encoder, benchmarks
and full docs are in progress.

## Layout

| Path | What |
|---|---|
| `zstd/` | the Clever package `zstd` (`clever.toml`): `xxhash64.clv`, `bitstream.clv`, `fse.clv`, `huffman.clv`, `literals.clv`, `sequences.clv`, `frame.clv`, `workspace.clv`, `errors.clv`; `zstd.clv` holds the C-ABI exports |
| `tests/` | the gate (`tests/run.sh`), the corpus generator, the C and wasm harnesses, the differential fuzzer |
| `bench/` | in-process benchmarks against libzstd |
| `tools/` | `clever.sh` (which compiler), `heavy.sh` (the host lock), `prove.sh`, `sites.py` |

## Build

```sh
tools/clever.sh c zstd/zstd.clv -o zstd.c          # C, one translation unit
tools/clever.sh header zstd/zstd.clv -o zstd_clever.h
tools/clever.sh wasm zstd/zstd.clv --direct -o zstd.wasm
```

`tools/clever.sh` runs `$CLEVER_BIN`, else `clever` on `PATH`, else
`../cleverlang/.lake/build/bin/clever`.

## C API

```c
uint64_t clever_zstd_dctx_size(void);
uint64_t clever_zstd_decompress_ws(uint8_t *dst, uint64_t dst_len, const uint8_t *src, uint64_t src_len,
                                   uint8_t *ws, uint64_t ws_len);
uint64_t clever_zstd_decompress(uint8_t *dst, uint64_t dst_len, const uint8_t *src, uint64_t src_len);
uint64_t clever_zstd_get_frame_content_size(const uint8_t *src, uint64_t src_len);
bool     clever_zstd_is_error(uint64_t r);
uint64_t clever_zstd_error_code(uint64_t r);
```

The functions are `ZSTD_decompress`, `ZSTD_decompressDCtx` with a caller-owned workspace,
`ZSTD_getFrameContentSize`, `ZSTD_isError` and `ZSTD_getErrorCode`. A result is a size or
`(size_t)-code`, with libzstd's error codes.

## Tests

`tests/run.sh` (about 90 s; `--full` for every level and MiB inputs).
