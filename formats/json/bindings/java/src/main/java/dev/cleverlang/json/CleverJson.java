package dev.cleverlang.json;

import static dev.cleverlang.json.JsonNative.*;
import static java.lang.foreign.ValueLayout.JAVA_BYTE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.nio.ByteBuffer;
import java.nio.CharBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Optional;

/** JSON validation, parsing, minification and queries, over the clever-json library (pure CleverLang). */
public final class CleverJson {
    private CleverJson() {}

    private static final int TOO_LARGE = 2;
    private static final int LONE_SURROGATE = 6;
    private static final int NOT_FOUND = 15;

    /** {@code code} is one of the codes of the clever-json README. */
    public static final class JsonException extends IllegalArgumentException {
        public final int code;

        JsonException(long code) {
            super("json: " + describe((int) code) + " (" + code + ")");
            this.code = (int) code;
        }
    }

    private static String describe(int code) {
        return switch (code) {
            case 1 -> "buffer too small";
            case 2 -> "input too large";
            case 3 -> "not UTF-8";
            case 4 -> "control character in a string";
            case 5 -> "bad escape";
            case 6 -> "lone surrogate";
            case 7 -> "unclosed string";
            case 8 -> "syntax error";
            case 9 -> "malformed number";
            case 10 -> "number out of range";
            case 11 -> "malformed literal";
            case 12 -> "nested too deeply";
            case 13 -> "malformed JSON Pointer";
            case 14 -> "corrupted tape";
            case 15 -> "not found";
            default -> "error";
        };
    }

    private static long check(long r) {
        if (clever_json_is_error(r)) throw new JsonException(clever_json_error_code(r));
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

    private static MemorySegment longs(Arena arena, long count) {
        return arena.allocate(JAVA_LONG, Math.max(count, 1));
    }

    private static void checkLength(byte[] data) {
        if (data.length > clever_json_max_len()) throw new JsonException(TOO_LARGE);
    }

    private static long validity(byte[] data) {
        if (data.length > clever_json_max_len()) return TOO_LARGE;
        try (Arena arena = Arena.ofConfined()) {
            long words = clever_json_idx_size(data.length), depth = clever_json_stack_size();
            return clever_json_validate(in(arena, data), data.length,
                arena.allocate(JAVA_INT, Math.max(words, 1)), words, longs(arena, depth), depth);
        }
    }

    /** Is data one RFC 8259 JSON text? */
    public static boolean isValid(byte[] data) {
        return validity(data) == 0;
    }

    /** Throws JsonException unless data is one JSON text. */
    public static void validate(byte[] data) {
        long code = validity(data);
        if (code != 0) throw new JsonException(code);
    }

    /**
     * data without the whitespace outside strings. It does not validate: call validate first
     * for untrusted text.
     */
    public static byte[] minify(byte[] data) {
        checkLength(data);
        try (Arena arena = Arena.ofConfined()) {
            long cap = clever_json_minify_size(data.length);
            MemorySegment dst = bytes(arena, cap);
            return out(dst, check(clever_json_minify(in(arena, data), data.length, dst, cap)));
        }
    }

    /** Parses one JSON text. */
    public static Document parse(String text) {
        try {
            ByteBuffer utf8 = StandardCharsets.UTF_8.newEncoder().encode(CharBuffer.wrap(text));
            byte[] data = new byte[utf8.remaining()];
            utf8.get(data);
            return parse(data);
        } catch (CharacterCodingException e) { // getBytes would replace it with '?'
            throw new JsonException(LONE_SURROGATE);
        }
    }

    /** Parses one JSON text. */
    public static Document parse(byte[] data) {
        checkLength(data);
        return new Document(data);
    }

    /** A parsed JSON text. Its native memory lives as long as it is reachable. */
    public static final class Document {
        private final MemorySegment tape;
        private final MemorySegment strs;
        private final long words;
        private final int length;

        private Document(byte[] data) {
            length = data.length;
            long tapeSize = clever_json_tape_size(length), strsSize = clever_json_strs_size(length);
            Arena own = Arena.ofAuto();
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment t = longs(arena, tapeSize);
                strs = bytes(own, strsSize).asSlice(0, strsSize);
                long padded = length + clever_json_padding();
                MemorySegment buf = bytes(arena, padded);
                MemorySegment.copy(data, 0, buf, JAVA_BYTE, 0, length);
                long idx = clever_json_idx_size(length), depth = clever_json_stack_size();
                words = check(clever_json_parse(buf, padded, length, arena.allocate(JAVA_INT, Math.max(idx, 1)), idx,
                    t, tapeSize, strs, strsSize, longs(arena, depth), depth));
                tape = longs(own, words).copyFrom(t.asSlice(0, 8 * words));
            }
        }

        /** The value of the whole text. */
        public Value root() {
            return new Value(this, 1);
        }

        /** The value a JSON Pointer (RFC 6901) names. */
        public Optional<Value> pointer(String pointer) {
            try (Arena arena = Arena.ofConfined()) {
                byte[] p = pointer.getBytes(StandardCharsets.UTF_8);
                return value(clever_json_pointer(tape, words, words, strs, strs.byteSize(), in(arena, p), p.length,
                    bytes(arena, p.length), p.length));
            }
        }

        /** The document as minified JSON in UTF-8. */
        public byte[] toJson() {
            try (Arena arena = Arena.ofConfined()) {
                long cap = clever_json_write_size(length), depth = clever_json_stack_size();
                MemorySegment dst = bytes(arena, cap);
                return out(dst, check(clever_json_write(tape, words, words, strs, strs.byteSize(), dst, cap,
                    longs(arena, depth), depth)));
            }
        }

        private Optional<Value> value(long r) {
            if (clever_json_is_error(r) && clever_json_error_code(r) == NOT_FOUND) return Optional.empty();
            return Optional.of(new Value(this, check(r)));
        }

        private long word(long at) {
            return tape.getAtIndex(JAVA_LONG, at);
        }

        private char tag(long at) {
            return (char) (word(at) >>> 56);
        }

        private String string(long at) {
            long i = word(at) & 0xFFFFFFFFFFFFFFL;
            int n = strs.get(JAVA_INT.withByteAlignment(1), i);
            return new String(strs.asSlice(i + 4, n).toArray(JAVA_BYTE), StandardCharsets.UTF_8);
        }

        /** The tape index after the value at at. */
        private long after(long at) {
            return switch (tag(at)) {
                case '{', '[' -> word(at) & 0xFFFFFFFFL;
                case 'l', 'u', 'd' -> at + 2;
                default -> at + 1;
            };
        }
    }

    public enum Kind { OBJECT, ARRAY, STRING, NUMBER, BOOLEAN, NULL }

    /** One value of a Document. An accessor of the wrong kind throws IllegalStateException. */
    public static final class Value {
        private final Document doc;
        private final long at;

        private Value(Document doc, long at) {
            this.doc = doc;
            this.at = at;
        }

        public Kind kind() {
            return switch (doc.tag(at)) {
                case '{' -> Kind.OBJECT;
                case '[' -> Kind.ARRAY;
                case '"' -> Kind.STRING;
                case 't', 'f' -> Kind.BOOLEAN;
                case 'n' -> Kind.NULL;
                default -> Kind.NUMBER;
            };
        }

        private void want(Kind kind) {
            if (kind() != kind) throw new IllegalStateException("JSON " + kind() + ", not " + kind);
        }

        /** The member key of an object (the first, if the key repeats). */
        public Optional<Value> get(String key) {
            want(Kind.OBJECT);
            try (Arena arena = Arena.ofConfined()) {
                byte[] k = key.getBytes(StandardCharsets.UTF_8);
                return doc.value(clever_json_find(doc.tape, doc.words, doc.words, doc.strs, doc.strs.byteSize(), at,
                    in(arena, k), k.length));
            }
        }

        /** Element i of an array. */
        public Optional<Value> get(int i) {
            want(Kind.ARRAY);
            if (i < 0) return Optional.empty();
            return doc.value(clever_json_index(doc.tape, doc.words, doc.words, at, i));
        }

        /** The elements of an array. */
        public List<Value> elements() {
            want(Kind.ARRAY);
            List<Value> list = new ArrayList<>();
            long end = doc.after(at) - 1;
            for (long i = at + 1; i < end; i = doc.after(i)) list.add(new Value(doc, i));
            return list;
        }

        /** The members of an object in order, repeated keys included. */
        public List<Map.Entry<String, Value>> members() {
            want(Kind.OBJECT);
            List<Map.Entry<String, Value>> list = new ArrayList<>();
            long end = doc.after(at) - 1;
            for (long i = at + 1; i < end; i = doc.after(i + 1)) {
                list.add(Map.entry(doc.string(i), new Value(doc, i + 1)));
            }
            return list;
        }

        public String asString() {
            want(Kind.STRING);
            return doc.string(at);
        }

        public boolean asBoolean() {
            want(Kind.BOOLEAN);
            return doc.tag(at) == 't';
        }

        /** An integer. Throws ArithmeticException for a double or one beyond long. */
        public long asLong() {
            want(Kind.NUMBER);
            if (doc.tag(at) != 'l') throw new ArithmeticException("not a long");
            return doc.word(at + 1);
        }

        /** Any number, as the nearest double. */
        public double asDouble() {
            want(Kind.NUMBER);
            long bits = doc.word(at + 1);
            return switch (doc.tag(at)) {
                case 'l' -> bits;
                case 'u' -> new java.math.BigInteger(Long.toUnsignedString(bits)).doubleValue();
                default -> Double.longBitsToDouble(bits);
            };
        }
    }
}
