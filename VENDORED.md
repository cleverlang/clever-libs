# Vendored code

The DEFLATE decoder and encoder and the CRC-32 come from **clever-png**, branch `main`,
commit `988344c26c392fc894357d5f6fd6c27a66c0636e` ("chore: migrate .clv source extension to
.clvr"), the way clever-gzip vendors clever-png's inflater: copied, `package png` renamed to
`package zip`. No other lane's unmerged branch is used.

| file | from clever-png | changes here |
|---|---|---|
| `src/errors.clvr` | `src/errors.clvr` | the PNG error codes (40..53) replaced by the zip and gzip codes; `SIZE_LIMIT` (from `chunks.clvr`) added |
| `src/checksum.clvr` | `src/checksum.clvr` | a second tier of 4 x 256-byte segments in `crc32Update` (entries of 1..8 KB), its constant `CRC_X_SEG2` and the tested law `crc_seg2_shift`. Adler-32 is unchanged (unused by zip, not compiled into dist/) |
| `src/huffdec.clvr` | `src/huffdec.clvr` | none |
| `src/inflate.clvr` | `src/inflate.clvr` | a dynamic block gets multi-literal table entries (`addTriples`) only with at least `TRIPLES_MIN_IN` = 2048 input bytes left: building them cost more than they saved on the short blocks of small zip entries (decoded output unchanged) |
| `src/huffenc.clvr` | `src/huffenc.clvr` | none |
| `src/match.clvr` | `src/match.clvr` | hash of 10..17 bits chosen by the input size (zlib: 15) so small entries clear a small table and large inputs see fewer false candidates; blocks of up to 32,767 symbols (zlib memLevel 9; was 16,383); the workspace layout moved accordingly (`E_WS` 794,336 bytes) |
| `src/deflate.clvr` | `src/deflate.clvr` | every level 1..9 uses the lazy parser with a level table calibrated against fflate 0.8.2 (levels 10..12: zlib 6, 8, 9's parameters); the greedy parser removed; the TOO_FAR rule (a match of 3 that far becomes literals) set per block from the previous block's code lengths instead of zlib's fixed 4096 |

The encoder's output still decodes with zlib (tests/c/deflate_rt.c, from clever-png's test)
but is no longer byte-identical to clever-png's or zlib's at a given level.

Tests adapted from clever-png: `tests/c/checksums.c`, `tests/c/inflate_rt.c`,
`tests/c/deflate_rt.c` (raw DEFLATE only, levels 0..12, the CRC tiers), `tools/clever.sh`,
`tools/heavy.sh`, `tools/prove.sh`, `tools/sites.py`, `tools/wasm_traps.py` (unchanged).
