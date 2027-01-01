/* ---- clever-kdf: the sizes the prototypes do not show (src/abi.h, appended to the header by
 * header_append in ffi.toml). hmac_sha256 writes exactly 32 bytes to out; hmac_sha256_verify
 * reads exactly 32 bytes of tag; hkdf_sha256_extract writes exactly 32 bytes to prk. Every other
 * buffer is a pointer and its length. docs/DESIGN.md, "API". */
#ifndef CLEVER_KDF_SHA256_LEN
#define CLEVER_KDF_SHA256_LEN 32
#endif
