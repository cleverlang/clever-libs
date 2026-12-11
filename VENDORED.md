# Vendored code

| files | from | commit | changes |
|---|---|---|---|
| src/errors.clvr, src/checksum.clvr, src/inflate.clvr, src/huffdec.clvr, src/deflate.clvr, src/huffenc.clvr, src/match.clvr | clever-png (`/Users/betterclever/projects/clever/clever-png`, branch main) | 988344c26c392fc894357d5f6fd6c27a66c0636e | first line `package png` → `package pdf`; nothing else |
| tools/heavy.sh, tools/prove.sh, tools/sites.py, tools/wasm_traps.py, lean-toolchain | clever-png | 988344c26c392fc894357d5f6fd6c27a66c0636e | none |
| tools/clever.sh | clever-png | 988344c26c392fc894357d5f6fd6c27a66c0636e | comment, no package store (crypto is a path dependency) |
| vendor/crypto/sha256.clvr, vendor/crypto/sha512.clvr, vendor/crypto/clever.toml | cleverlang `lib/crypto` (`git show HEAD:lib/crypto/...`) | ab905eeb4d46ccfafd9e72d652c23bc876306967 | none |

`SIZE_LIMIT` (used by the vendored deflate) is defined in src/pdferr.clvr, copied from
clever-png's src/chunks.clvr at the same commit.

Not vendored, written here: MD5, RC4 and AES-128/256 (src/cryptprim.clvr) on the prelude's
AES round intrinsics (cleverlang's lib/crypto at that commit has no MD5, RC4 or AES-CBC),
and the small-input zlib encoder (src/zsmall.clvr).

To update: copy the files from the new commit, put back the `package pdf` line, run
tests/run.sh, and change the commit here.
