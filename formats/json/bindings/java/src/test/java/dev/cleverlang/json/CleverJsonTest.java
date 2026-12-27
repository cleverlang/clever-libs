package dev.cleverlang.json;

import dev.cleverlang.json.CleverJson.Document;
import dev.cleverlang.json.CleverJson.JsonException;
import dev.cleverlang.json.CleverJson.Kind;
import dev.cleverlang.json.CleverJson.Value;
import java.nio.charset.StandardCharsets;

/** Run with {@code java --enable-native-access=ALL-UNNAMED}. */
public final class CleverJsonTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static byte[] utf8(String s) {
        return s.getBytes(StandardCharsets.UTF_8);
    }

    private static void fails(int code, Runnable f) {
        try {
            f.run();
        } catch (JsonException e) {
            check(e.code == code, e.getMessage());
            return;
        }
        throw new AssertionError("no exception");
    }

    private static void invalid(int code, String text) {
        check(!CleverJson.isValid(utf8(text)), text);
        fails(code, () -> CleverJson.validate(utf8(text)));
        fails(code, () -> CleverJson.parse(text));
    }

    public static void main(String[] args) {
        String text = "{\"a\": [1, -2, 18446744073709551615, 1.5e300, true, null],"
            + " \"b\": {\"é\\n\": \"x\\u00e9\\ud83d\\ude00\"}, \"e~f\": [[], {\"k\": [0]}]}";
        CleverJson.validate(utf8(text));
        check(CleverJson.isValid(utf8("[".repeat(1024) + "]".repeat(1024))), "depth");
        invalid(8, "");
        invalid(8, "[1,]");
        invalid(7, "\"a");
        invalid(9, "01");
        invalid(10, "1e999");
        invalid(11, "nul");
        invalid(12, "[".repeat(1025) + "]".repeat(1025));
        invalid(6, "\"\\ud800\"");
        fails(6, () -> CleverJson.parse("\"\ud800\""));
        fails(3, () -> CleverJson.validate(new byte[] {'"', (byte) 0xff, '"'}));

        Document doc = CleverJson.parse(text);
        Value root = doc.root(), a = root.get("a").orElseThrow();
        check(root.kind() == Kind.OBJECT && root.members().size() == 3, "root");
        check(root.members().get(2).getKey().equals("e~f"), "key");
        check(a.elements().size() == 6 && a.get(1).orElseThrow().asLong() == -2, "long");
        check(a.get(2).orElseThrow().asDouble() == 0x1p64 && a.get(3).orElseThrow().asDouble() == 1.5e300, "double");
        check(a.get(4).orElseThrow().asBoolean() && a.get(5).orElseThrow().kind() == Kind.NULL, "literals");
        check(root.get("b").orElseThrow().get("é\n").orElseThrow().asString().equals("xé😀"), "string");
        check(doc.pointer("/e~0f/1/k/0").orElseThrow().asLong() == 0, "pointer");
        check(doc.pointer("/a/6").isEmpty() && root.get("x").isEmpty() && a.get(6).isEmpty(), "absent");
        fails(13, () -> doc.pointer("a"));
        String out = new String(CleverJson.parse(" { \"a b\" : [ 1.0 , \"\\u00e9\" ] } ").toJson(),
            StandardCharsets.UTF_8);
        check(out.equals("{\"a b\":[1.0,\"é\"]}"), out);
        check(new String(CleverJson.minify(utf8(" [ 1 , \"a b\" ] "))).equals("[1,\"a b\"]"), "minify");
        fails(7, () -> CleverJson.minify(utf8("\"a")));
        System.out.println("CleverJsonTest: ok");
    }
}
