#ifndef RUST_TAR_H
#define RUST_TAR_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint64_t entries;
  uint64_t files;
  uint64_t dirs;
  uint64_t links;
  uint64_t data_bytes;
  uint64_t path_bytes;
  uint64_t digest;
} rust_tar_stats;

/* Scan an in-memory tar archive using Rust `tar::Archive`.
 * Returns 0 on success (filling *out), or negative error code on parse error. */
int rust_tar_scan(const uint8_t *buf, size_t len, rust_tar_stats *out);

/* Write `n` synthetic entries into a freshly allocated Vec<u8> via Rust `tar::Builder`,
 * copying into `out_buf` (up to `out_cap`). Returns total bytes written, or -1 on error. */
int64_t rust_tar_write_batch(
  const char *const *paths,
  const size_t *path_lens,
  const uint8_t *const *datas,
  const size_t *data_lens,
  const uint32_t *modes,
  size_t count,
  uint8_t *out_buf,
  size_t out_cap
);

#endif
