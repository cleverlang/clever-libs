package dev.cleverlang.lz4;

import static dev.cleverlang.lz4.Lz4Native.*;
import static java.lang.foreign.ValueLayout.JAVA_BYTE;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/** LZ4 blocks and frames, over the clever-lz4 library (pure CleverLang). */
public final class CleverLz4 {
    private CleverLz4() {}

    /** What decompress(data) refuses to exceed. */
    public static final int DEFAULT_MAX_SIZE = 1 << 28;
    private static final int DST_TOO_SMALL = 11;

    /** {@code code} is an LZ4F_errorCodes value. */
    public static final class Lz4Exception extends IllegalArgumentException {
        public final int code;

        Lz4Exception(long code) {
            super("lz4: " + describe((int) code) + " (" + code + ")");
            this.code = (int) code;
        }
    }

    private static String describe(int code) {
        return switch (code) {
            case 2 -> "bad block size";
            case 3 -> "bad block mode";
            case 4 -> "bad parameter";
            case 5 -> "bad level";
            case 6 -> "wrong header version";
            case 7 -> "wrong block checksum";
            case 8 -> "reserved flag set";
            case 10 -> "input too large";
            case 11 -> "output too large";
            case 12 -> "incomplete frame header";
            case 13 -> "not an LZ4 frame";
            case 14 -> "wrong frame size";
            case 16 -> "decompression failed";
            case 17 -> "wrong header checksum";
            case 18 -> "wrong content checksum";
            default -> "error";
        };
    }

    private static long check(long r) {
        if (clever_lz4_is_error(r)) throw new Lz4Exception(clever_lz4_error_code(r));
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
                if (!clever_lz4_is_error(r)) return out(dst, r);
                if (clever_lz4_error_code(r) != DST_TOO_SMALL || size == maxSize) check(r);
            }
        }
    }

    /**
     * One raw LZ4 block. Levels 3 to 12 use LZ4-HC; below, the fast compressor (level -k:
     * acceleration k + 1). The block does not record its size.
     */
    public static byte[] compressBlock(byte[] data, int level) {
        long cap = clever_lz4_compress_bound(data.length);
        if (cap == 0) throw new Lz4Exception(10);
        boolean hc = level >= 3;
        long size = hc ? clever_lz4_ws_size_hc() : clever_lz4_ws_size_fast();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment src = in(arena, data), dst = bytes(arena, cap), ws = bytes(arena, size);
            return out(dst, check(hc
                ? clever_lz4_compress_hc_ws(src, data.length, dst, cap, Math.min(level, 12), ws, size)
                : clever_lz4_compress_fast_ws(src, data.length, dst, cap, 1L - Math.min(level, 0), ws, size)));
        }
    }

    /** The content of one raw block, which must fit in maxSize bytes. */
    public static byte[] decompressBlock(byte[] data, int maxSize) {
        if (maxSize < 0) throw new IllegalArgumentException("maxSize must not be negative");
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment dst = bytes(arena, maxSize);
            return out(dst, check(clever_lz4_decompress_safe(in(arena, data), data.length, dst, maxSize)));
        }
    }

    /**
     * How compress writes a frame.
     *
     * @param level 3 to 12: LZ4-HC; below: the fast compressor
     * @param blockSizeId 4 (64 KiB) to 7 (4 MiB); 0 selects 4
     * @param storeSize record the content size in the header
     */
    public record FrameOptions(int level, int blockSizeId, boolean independentBlocks, boolean blockChecksum,
        boolean contentChecksum, boolean storeSize) {
        public FrameOptions {
            if (blockSizeId != 0 && (blockSizeId < 4 || blockSizeId > 7)) throw new Lz4Exception(2);
        }

        /** 64 KiB linked blocks, no checksum, the content size recorded. */
        public static FrameOptions ofLevel(int level) {
            return new FrameOptions(level, 0, false, false, false, true);
        }
    }

    /** One LZ4 frame that records its content size, by the fast compressor. */
    public static byte[] compress(byte[] data) {
        return compress(data, FrameOptions.ofLevel(0));
    }

    /** One LZ4 frame, byte for byte LZ4F_compressFrame's. */
    public static byte[] compress(byte[] data, FrameOptions o) {
        int level = Math.min(o.level, 12);
        long opts = (o.independentBlocks ? 1 : 0) | (o.blockChecksum ? 2 : 0) | (o.contentChecksum ? 4 : 0)
            | (o.storeSize ? 8 : 0);
        try (Arena arena = Arena.ofConfined()) {
            long cap = check(clever_lz4f_compress_bound(data.length, o.blockSizeId, opts));
            long size = check(clever_lz4f_ws_size(level));
            MemorySegment dst = bytes(arena, cap);
            return out(dst, check(clever_lz4f_compress_ws(dst, cap, in(arena, data), data.length, level,
                o.blockSizeId, opts, bytes(arena, size), size)));
        }
    }

    /** The content of every frame of data, at most DEFAULT_MAX_SIZE bytes. */
    public static byte[] decompress(byte[] data) {
        return decompress(data, DEFAULT_MAX_SIZE);
    }

    /** The content of every frame of data. More than maxSize bytes is error 11. */
    public static byte[] decompress(byte[] data, int maxSize) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment src = in(arena, data);
            // The declared size is untrusted: a first guess, capped by maxSize.
            long declared = clever_lz4f_content_size(src, data.length);
            long first = declared == 0 || clever_lz4_is_error(declared) ? 4L * data.length
                : declared < 0 ? Long.MAX_VALUE : declared;
            return grow(first, maxSize, (dst, n) -> clever_lz4f_decompress(dst, n, src, data.length));
        }
    }
}
