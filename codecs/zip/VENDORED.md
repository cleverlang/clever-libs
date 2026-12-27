# Vendored code

The DEFLATE decoder and encoder and the CRC-32 come from **media/png** of this repository
(branch `perf/0.4.3-deflate`): copied, `package png` renamed to `package zip`. After a change there,
merge it by hand where the table lists a difference.

| file | from media/png | changes here |
|---|---|---|
| `src/errors.clvr` | `src/errors.clvr` | the PNG error codes (40..53) replaced by the zip and gzip codes; `SIZE_LIMIT` (from `chunks.clvr`) added |
| `src/checksum.clvr` | `src/checksum.clvr` | a second tier of 4 x 256-byte segments in `crc32Update` (entries of 1..8 KB, where there is no carry-less multiply), its constant `CRC_X_SEG2` and the tested law `crc_seg2_shift`. Adler-32 is unchanged (unused by zip, not compiled into the library) |
| `src/huffdec.clvr` | the same | `buildTable` fills the primary table by doubling, length by length, and passes over eight unused symbols at a time |
| `src/inflate.clvr` | the same | `tableBlock`, a loop of its own for blocks with little input left; `readDynamic` and `buildPre` keep the bit buffer in registers; `fastBlock` takes a split step near the output's start whole |
| `src/huffenc.clvr`, `src/match.clvr`, `src/parse.clvr`, `src/fast.clvr` | the same | none |
| `src/deflate.clvr` | `src/deflate.clvr` | levels 10..12 (`MAX_LEVEL`): level 9 with 24, 48 and 96 candidates instead of 12. Level 2, and level 1 below 32 KiB, are level 3: the faster parser's output is larger there than fflate's at the same level |

The encoder's output decodes with zlib (tests/c/deflate_rt.c, from clever-png's test); it is
not zlib's byte for byte at any level.

Tests adapted from clever-png: `tests/c/checksums.c`, `tests/c/inflate_rt.c`,
`tests/c/deflate_rt.c` (raw DEFLATE only, levels 0..12, the CRC tiers), `tools/clever.sh`,
`tools/heavy.sh`, `tools/prove.sh`, `tools/sites.py`, `tools/wasm_traps.py` (unchanged).
