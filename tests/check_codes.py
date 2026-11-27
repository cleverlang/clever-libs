#!/usr/bin/env python3
"""The encoder's sequence codes against an independent model, for every length.

zstd/block_enc.clvr's llCode / mlCode pick, for a literal length or a match length, the
code whose range [baseline, baseline + 2^extra) holds it, in the decoder's tables
(RFC 8878 §3.1.1.3.2.1.1, the tables of zstd/fse.clvr). This checks the claim for every
literal length below 2^17 and every match length from 3 to 2^17 + 2, with the tables
transcribed from the RFC and the code functions transcribed from block_enc.clvr: the
laws `ll_code_covers` and `ml_code_covers` (tested in Clever, not proven).
"""
LL_BASE = list(range(16)) + [16, 18, 20, 22, 24, 28, 32, 40, 48, 64, 128, 256, 512, 1024, 2048, 4096,
                             8192, 16384, 32768, 65536]
LL_BITS = [0] * 16 + [1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]
ML_BASE = list(range(3, 35)) + [35, 37, 39, 41, 43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051,
                                4099, 8195, 16387, 32771, 65539]
ML_BITS = [0] * 32 + [1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]


def hb(x):
    return x.bit_length() - 1 if x else 0


def ll_code(ll):
    if ll < 16: return ll
    if ll >= 64: return 35 if ll >= 65536 else hb(ll) + 19
    if ll < 24: return 16 + ((ll - 16) >> 1)
    if ll < 32: return 20 + ((ll - 24) >> 2)
    if ll < 48: return 22 + ((ll - 32) >> 3)
    return 24


def ml_code(mb):
    if mb < 32: return mb
    if mb >= 128: return 52 if mb >= 65536 else hb(mb) + 36
    if mb < 40: return 32 + ((mb - 32) >> 1)
    if mb < 48: return 36 + ((mb - 40) >> 2)
    if mb < 64: return 38 + ((mb - 48) >> 3)
    if mb < 96: return 40 + ((mb - 64) >> 4)
    return 42


bad = [ll for ll in range(1 << 17) if not (LL_BASE[ll_code(ll)] <= ll < LL_BASE[ll_code(ll)] + (1 << LL_BITS[ll_code(ll)]))]
bad += [mb for mb in range(1 << 17) if not (ML_BASE[ml_code(mb)] <= mb + 3 < ML_BASE[ml_code(mb)] + (1 << ML_BITS[ml_code(mb)]))]
print(f"sequence codes: {2 << 17} lengths checked, {len(bad)} outside their code's range")
raise SystemExit(1 if bad else 0)
