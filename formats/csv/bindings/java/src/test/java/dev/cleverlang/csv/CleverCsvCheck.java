package dev.cleverlang.csv;

import static java.nio.charset.StandardCharsets.UTF_8;

import dev.cleverlang.csv.CleverCsv.CsvException;

/** A plain program, so that the test needs nothing but a JDK. */
public final class CleverCsvCheck {
  private static void check(boolean ok, String what) {
    if (!ok) {
      throw new AssertionError(what);
    }
  }

  private static <T extends Throwable> T fails(Class<T> type, Runnable body) {
    try {
      body.run();
    } catch (Throwable t) {
      return type.cast(t);
    }
    throw new AssertionError("no " + type.getSimpleName());
  }

  private static byte[] b(String s) {
    return s.getBytes(UTF_8);
  }

  private static String s(byte[] b) {
    return new String(b, UTF_8);
  }

  public static void main(String[] args) {
    var t = CleverCsv.parse(b("\ufeffid,note\r\n1,\"a, \"\"b\"\"\"\r\n2,é\r\n"));
    check(t.records() == 3 && t.width() == 2, "size");
    check(s(t.get(0, 0)).equals("id") && t.getString(1, 1).equals("a, \"b\""), "fields");
    check(t.getString(2, 1).equals("é"), "UTF-8");
    for (int[] at : new int[][] {{3, 0}, {0, 2}, {-1, 0}, {0, -1}}) {
      fails(IndexOutOfBoundsException.class, () -> t.get(at[0], at[1]));
    }
    check(CleverCsv.parse(b("")).records() == 0, "empty");
    check(CleverCsv.parse(b(",,,\n".repeat(100_000))).records() == 100_000, "many fields");

    var f = CleverCsv.parse(b("a\n\n1;2;3\n\n4;5"), ';', CleverCsv.FLEXIBLE | CleverCsv.SKIP_BLANK);
    check(f.columns(0) == 1 && f.columns(1) == 3 && f.columns(2) == 2, "widths");
    check(s(f.row(2).get(1)).equals("5"), "last");

    byte[] bad = b("a,b\n1,\"2\"x\n");
    for (Runnable r : new Runnable[] {() -> CleverCsv.validate(bad), () -> CleverCsv.parse(bad)}) {
      var e = fails(CsvException.class, r);
      check(e.code == 5 && e.offset == 9 && e.row == 1 && e.column == 1, e.getMessage());
    }
    CleverCsv.validate(b("a,b\n1,2\n"));
    check(fails(CsvException.class, () -> CleverCsv.parse(b("a"), '"', 0)).code == 2, "delimiter");

    check(s(CleverCsv.unescape(b("\"b \"\"c\"\"\""))).equals("b \"c\""), "unescape");
    check(s(CleverCsv.writeField(b("a \"b\""))).equals("\"a \"\"b\"\"\""), "quoted");
    check(s(CleverCsv.writeField(b(""), ',', 0, true)).equals("\"\""), "alone");
    check(s(CleverCsv.writeField(b("=1"), ',', CleverCsv.FORMULA_PREFIX, false)).equals("'=1"), "prefix");
    fails(CsvException.class, () -> CleverCsv.writeField(b("=1"), ',', CleverCsv.FORMULA_REJECT, false));
    System.out.println("ok java " + Runtime.version());
  }
}
