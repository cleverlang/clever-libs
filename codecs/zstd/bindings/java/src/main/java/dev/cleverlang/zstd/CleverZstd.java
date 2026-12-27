package dev.cleverlang.zstd;

import static dev.cleverlang.zstd.ZstdNative.*;
import static java.lang.foreign.ValueLayout.JAVA_BYTE;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.OptionalLong;

/** Zstandard frames, over the clever-zstd library (pure CleverLang). */
public final class CleverZstd {
    private CleverZstd() {}

    public static final int DEFAULT_LEVEL = 3;
    /** What decompress(data) refuses to exceed. */
    public static final int DEFAULT_MAX_SIZE = 1 << 28;
    private static final int DST_TOO_SMALL = 70;

    /** {@code code} is a ZSTD_ErrorCode. */
    public static final class ZstdException extends IllegalArgumentException {
        public final int code;

        ZstdException(long code) {
            super("zstd: " + describe((int) code) + " (" + code + ")");
            this.code = (int) code;
        }
    }

    private static String describe(int code) {
        return switch (code) {
            case 10 -> "not a zstd frame";
            case 14 -> "unsupported frame parameter";
            case 16 -> "window too large";
            case 20 -> "corrupted data";
            case 22 -> "wrong checksum";
            case 24 -> "bad literals header";
            case 30 -> "corrupted dictionary";
            case 32 -> "wrong dictionary";
            case 42 -> "parameter out of bound";
            case 44 -> "table log too large";
            case 66 -> "workspace too small";
            case 70 -> "output too large";
            case 72 -> "truncated or wrong source size";
            default -> "error";
        };
    }

    private static long check(long r) {
        if (clever_zstd_is_error(r)) throw new ZstdException(clever_zstd_error_code(r));
        return r;
    }

    /** A native copy of data; never the null pointer. */
    private static MemorySegment in(Arena arena, byte[] data) {
        MemorySegment s = bytes(arena, data.length);
        MemorySegment.copy(data, 0, s, JAVA_BYTE, 0, data.length);
        return s;
    }

    private static MemorySegment bytes(Arena arena, long size) {
        return arena.allocate(Math.max(size, 1), 16);
    }

    private static byte[] out(MemorySegment s, long size) {
        return s.asSlice(0, size).toArray(JAVA_BYTE);
    }

    private interface Decoder {
        long decode(MemorySegment dst, long size);
    }

    /** Runs decoder on a buffer that grows up to maxSize bytes. */
    private static byte[] grow(long first, int maxSize, Decoder decoder) {
        if (maxSize < 0) throw new IllegalArgumentException("maxSize must not be negative");
        for (long size = Math.min(first, maxSize);; size = Math.min(Math.max(4 * size, 1 << 16), maxSize)) {
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment dst = bytes(arena, size);
                long r = decoder.decode(dst, size);
                if (!clever_zstd_is_error(r)) return out(dst, r);
                if (clever_zstd_error_code(r) != DST_TOO_SMALL || size == maxSize) check(r);
            }
        }
    }

    /** One frame holding data, at level 3. */
    public static byte[] compress(byte[] data) {
        return compress(data, DEFAULT_LEVEL, false);
    }

    /** One frame holding data, at level 1 to 19 (0: 3), with a content checksum if asked. */
    public static byte[] compress(byte[] data, int level, boolean checksum) {
        if (level < 0 || level > 19) throw new IllegalArgumentException("level must be 1 to 19 (0: 3)");
        try (Arena arena = Arena.ofConfined()) {
            long cap = check(clever_zstd_compress_bound(data.length));
            long size = check(clever_zstd_cctx_size(level, data.length));
            MemorySegment dst = bytes(arena, cap);
            return out(dst, check(clever_zstd_compress_ws(dst, cap, in(arena, data), data.length, level, checksum,
                bytes(arena, size), size)));
        }
    }

    /** The content size the first frame of data declares, if it declares one. */
    public static OptionalLong contentSize(byte[] data) {
        try (Arena arena = Arena.ofConfined()) {
            long n = clever_zstd_get_frame_content_size(in(arena, data), data.length);
            if (n == -2) throw new ZstdException(10);
            return n == -1 ? OptionalLong.empty() : OptionalLong.of(n);
        }
    }

    /** The content of every frame of data, at most DEFAULT_MAX_SIZE bytes. */
    public static byte[] decompress(byte[] data) {
        return decompress(data, DEFAULT_MAX_SIZE);
    }

    /** The content of every frame of data. More than maxSize bytes is error 70. */
    public static byte[] decompress(byte[] data, int maxSize) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment src = in(arena, data);
            long size = clever_zstd_dctx_size();
            MemorySegment ws = bytes(arena, size);
            // The declared size is untrusted: a first guess, capped by maxSize.
            long declared = clever_zstd_get_frame_content_size(src, data.length);
            long first = declared == -1 || declared == -2 ? 4L * data.length
                : declared < 0 ? Long.MAX_VALUE : declared;
            return grow(first, maxSize,
                (dst, n) -> clever_zstd_decompress_ws(dst, n, src, data.length, ws, size));
        }
    }
}
