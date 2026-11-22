/* The lz4_flex references (bench/rust/build.sh): a size, or -1 on any error.
 * lz4flex_*: lz4_flex 0.14.2's defaults (safe decoder and encoder);
 * lz4flexu_*: lz4_flex 0.14.2 without safe-decode and safe-encode (its fastest mode). */
#pragma once
#include <stddef.h>
#include <stdint.h>
int64_t lz4flex_compress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
int64_t lz4flex_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
int64_t lz4flex_frame_compress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
int64_t lz4flex_frame_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
int64_t lz4flexu_compress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
int64_t lz4flexu_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
int64_t lz4flexu_frame_compress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
int64_t lz4flexu_frame_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);
