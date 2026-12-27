package dev.cleverlang.utf8;

import static dev.cleverlang.utf8.Utf8Native.*;
import static java.lang.foreign.ValueLayout.JAVA_BYTE;
import static java.lang.foreign.ValueLayout.JAVA_INT;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/** UTF-8 validation and counting, over the clever-utf8 library (pure CleverLang). */
public final class CleverUtf8 {
    private CleverUtf8() {}

    /** The input is not UTF-8. */
    public static final class Utf8Exception extends IllegalArgumentException {
        /** 1 header bits, 2 too short, 3 too long, 4 overlong, 5 too large, 6 surrogate. */
        public final int code;
        /** The byte offset of the character in error. */
        public final long position;

        Utf8Exception(int code, long position) {
            super("invalid UTF-8 at byte " + position + ": " + describe(code));
            this.code = code;
            this.position = position;
        }
    }

    private static String describe(int code) {
        return switch (code) {
            case 1 -> "header bits";
            case 2 -> "too short";
            case 3 -> "too long";
            case 4 -> "overlong";
            case 5 -> "too large";
            case 6 -> "surrogate";
            default -> "error";
        };
    }

    private static long check(long r) {
        if (clever_utf8_is_error(r)) {
            throw new Utf8Exception((int) clever_utf8_error_code(r), clever_utf8_error_pos(r));
        }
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

    public static boolean isValid(byte[] data) {
        try (Arena arena = Arena.ofConfined()) {
            return !clever_utf8_is_error(clever_utf8_validate(in(arena, data), data.length));
        }
    }

    /** Throws Utf8Exception at the first error. */
    public static void validate(byte[] data) {
        try (Arena arena = Arena.ofConfined()) {
            check(clever_utf8_validate(in(arena, data), data.length));
        }
    }

    /** The number of code points. Uses four scratch bytes per input byte. */
    public static long count(byte[] data) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment scratch = arena.allocate(JAVA_INT, Math.max(data.length, 1));
            return check(clever_utf8_to_utf32(scratch, data.length, in(arena, data), data.length));
        }
    }

    /** The length of the String that data decodes to. */
    public static long utf16Length(byte[] data) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment src = in(arena, data);
            check(clever_utf8_validate(src, data.length));
            return clever_utf16_len_from_utf8(src, data.length);
        }
    }
}
