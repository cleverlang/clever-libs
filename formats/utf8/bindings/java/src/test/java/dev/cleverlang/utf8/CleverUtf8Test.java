package dev.cleverlang.utf8;

import dev.cleverlang.utf8.CleverUtf8.Utf8Exception;
import java.nio.charset.StandardCharsets;

/** Run with {@code java --enable-native-access=ALL-UNNAMED}. */
public final class CleverUtf8Test {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void invalid(int code, long position, int... data) {
        byte[] b = new byte[data.length];
        for (int i = 0; i < b.length; i++) b[i] = (byte) data[i];
        check(!CleverUtf8.isValid(b), "accepted");
        for (Runnable f : new Runnable[] {() -> CleverUtf8.validate(b), () -> CleverUtf8.count(b),
            () -> CleverUtf8.utf16Length(b)}) {
            try {
                f.run();
            } catch (Utf8Exception e) {
                check(e.code == code && e.position == position, e.getMessage());
                continue;
            }
            throw new AssertionError("no exception");
        }
    }

    public static void main(String[] args) {
        for (String s : new String[] {"", "abc", "aé€😀", "\0", "é".repeat(1000)}) {
            byte[] b = s.getBytes(StandardCharsets.UTF_8);
            CleverUtf8.validate(b);
            check(CleverUtf8.isValid(b), s);
            check(CleverUtf8.count(b) == s.codePointCount(0, s.length()), s);
            check(CleverUtf8.utf16Length(b) == s.length(), s);
        }
        invalid(1, 2, 'a', 'b', 0xff);
        invalid(2, 0, 0xe2, 0x82);
        invalid(3, 1, 'a', 0x80);
        invalid(4, 0, 0xc0, 0xaf);
        invalid(5, 0, 0xf4, 0x90, 0x80, 0x80);
        invalid(6, 3, 'x', 'y', 'z', 0xed, 0xa0, 0x80);
        System.out.println("CleverUtf8Test: ok");
    }
}
