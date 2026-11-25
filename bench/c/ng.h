#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
typedef struct NgKeys NgKeys;
typedef struct NgFrames NgFrames;
NgKeys *ng_keys(uint64_t alg, const uint8_t *secret);
size_t ng_protect(NgKeys *, uint8_t *buf, size_t h, uint64_t pn, size_t n, size_t p);
void ngb_protect(uint64_t, NgKeys *, uint8_t *, const uint8_t *, size_t, size_t, size_t, uint64_t);
uint64_t ngb_roundtrip(uint64_t, NgKeys *, uint8_t *, const uint8_t *, size_t, size_t, size_t, size_t, uint64_t);
void ngb_initial_keys(uint64_t, const uint8_t *, size_t);
uint64_t ngb_initial(uint64_t, const uint8_t *, size_t, uint8_t *, uint64_t);
uint64_t ng_frames_parse(const uint8_t *, size_t);
uint64_t ngb_frames_parse(uint64_t, const uint8_t *, size_t);
NgFrames *ng_frames(const uint8_t *, size_t);
size_t ng_frames_write(NgFrames *, uint8_t *, size_t);
void ngb_frames_write(uint64_t, NgFrames *, uint8_t *, size_t);
void ngb_varints_decode(uint64_t, const uint8_t *, size_t, uint64_t *);
size_t ng_varints_encode(uint8_t *, size_t, const uint64_t *, size_t);
void ngb_varints_encode(uint64_t, uint8_t *, size_t, const uint64_t *, size_t);
size_t ng_headers_frame(const uint8_t *, const uint32_t *, size_t, uint8_t *, size_t);
size_t ng_headers_decode(const uint8_t *, size_t, uint8_t *, size_t *);
void ngb_headers_frame(uint64_t, const uint8_t *, const uint32_t *, size_t, uint8_t *, size_t);
void ngb_headers_decode(uint64_t, const uint8_t *, size_t);
