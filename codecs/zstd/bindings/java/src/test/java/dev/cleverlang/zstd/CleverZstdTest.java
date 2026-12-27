package dev.cleverlang.zstd;

import dev.cleverlang.zstd.CleverZstd.ZstdException;
import java.util.Arrays;
import java.util.Random;

/** Run with {@code java --enable-native-access=ALL-UNNAMED}. */
public final class CleverZstdTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void fails(int code, byte[] data, int maxSize) {
        try {
            CleverZstd.decompress(data, maxSize);
        } catch (ZstdException e) {
            check(code == 0 || e.code == code, e.getMessage());
            return;
        }
        throw new AssertionError("no exception");
    }

    public static void main(String[] args) {
        byte[] noise = new byte[200_000];
        new Random(1).nextBytes(noise);
        byte[] text = "hello ".repeat(10_000).getBytes();
        for (byte[] data : new byte[][] {{}, {1}, text, new byte[1 << 20], noise}) {
            for (int level : new int[] {0, 1, 3, 9, 19}) {
                byte[] c = CleverZstd.compress(data, level, level == 9);
                check(CleverZstd.contentSize(c).getAsLong() == data.length, "size");
                check(Arrays.equals(CleverZstd.decompress(c), data), "round trip");
            }
        }
        byte[] c = CleverZstd.compress(text, 3, true);
        check(c.length < 100, "ratio");
        fails(70, c, 0);
        fails(70, c, text.length - 1);
        fails(0, "not zstd".getBytes(), 100);
        fails(0, Arrays.copyOf(c, c.length - 1), 1 << 20);
        c[c.length - 1] ^= 1;
        fails(22, c, 1 << 20);
        System.out.println("CleverZstdTest: ok");
    }
}
