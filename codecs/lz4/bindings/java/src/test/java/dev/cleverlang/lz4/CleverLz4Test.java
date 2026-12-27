package dev.cleverlang.lz4;

import dev.cleverlang.lz4.CleverLz4.FrameOptions;
import dev.cleverlang.lz4.CleverLz4.Lz4Exception;
import java.util.Arrays;
import java.util.Random;

/** Run with {@code java --enable-native-access=ALL-UNNAMED}. */
public final class CleverLz4Test {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void fails(int code, Runnable f) {
        try {
            f.run();
        } catch (Lz4Exception e) {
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
            for (int level : new int[] {-5, 0, 3, 9, 12}) {
                byte[] b = CleverLz4.compressBlock(data, level);
                check(Arrays.equals(CleverLz4.decompressBlock(b, data.length), data), "block");
                if (data.length > 0) fails(0, () -> CleverLz4.decompressBlock(b, data.length - 1));
                for (FrameOptions o : new FrameOptions[] {FrameOptions.ofLevel(level),
                    new FrameOptions(level, 7, true, true, true, false)}) {
                    check(Arrays.equals(CleverLz4.decompress(CleverLz4.compress(data, o)), data), "frame");
                }
            }
        }
        byte[] c = CleverLz4.compress(text, new FrameOptions(0, 0, false, false, true, true));
        fails(11, () -> CleverLz4.decompress(c, 0));
        fails(11, () -> CleverLz4.decompress(c, text.length - 1));
        fails(0, () -> CleverLz4.decompress("not lz4!".getBytes()));
        fails(0, () -> CleverLz4.decompress(Arrays.copyOf(c, c.length - 1)));
        c[c.length - 1] ^= 1;
        fails(18, () -> CleverLz4.decompress(c));
        fails(2, () -> new FrameOptions(0, 3, false, false, false, true));
        System.out.println("CleverLz4Test: ok");
    }
}
