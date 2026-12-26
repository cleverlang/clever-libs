package dev.cleverlang.csv;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_BOOLEAN;
import static java.lang.foreign.ValueLayout.JAVA_BYTE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

import java.io.IOException;
import java.io.InputStream;
import java.io.UncheckedIOException;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.invoke.MethodHandle;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;

/**
 * CSV (RFC 4180) by the CleverLang engine, over the C ABI of {@code libclever_csv}, without JNI
 * (JDK 22 or later).
 *
 * <pre>{@code
 * var t = CleverCsv.parse("id,note\n1,\"a, \"\"b\"\"\"\n".getBytes(UTF_8));
 * t.getString(1, 1);   // a, "b"
 * }</pre>
 *
 * The library is the file that the system property {@code clever.csv.library} or the environment
 * variable {@code CLEVER_CSV_LIB} names, else the one in the jar, else one that the system finds.
 */
public final class CleverCsv {
  /** Reading: quotes inside unquoted fields and bytes after a closing quote are let through. */
  public static final int LENIENT = 1;
  /** Reading: records may have different widths. */
  public static final int FLEXIBLE = 2;
  /** Reading: blank lines are no records. */
  public static final int SKIP_BLANK = 4;
  /** Reading: a byte order mark at the start is skipped. */
  public static final int SKIP_BOM = 8;
  /** Reading: the input must be UTF-8. */
  public static final int UTF8 = 16;

  /** Writing: every field is quoted. */
  public static final int QUOTE_ALL = 2;
  /** Writing: a field that a spreadsheet would run is an error. */
  public static final int FORMULA_REJECT = 4;
  /** Writing: a field that a spreadsheet would run gets a ' before it. */
  public static final int FORMULA_PREFIX = 8;

  private static final int ROOM = 1;
  private static final int ARGUMENT = 2;
  private static final long NO_ROOM = -1L;
  private static final long FORMULA = -2L;

  private static final String[] ERRORS = {
    "ok", "room", "this byte cannot be a delimiter", "unterminated quote", "unexpected quote",
    "invalid byte after a quote", "inconsistent width", "invalid UTF-8", "field too long",
    "too many columns", "too many records", "input too large"
  };

  private static final SymbolLookup LIBRARY = load();
  private static final MethodHandle INDEX_SIZE = handle("index_size", JAVA_LONG, JAVA_LONG);
  private static final MethodHandle VALIDATE = handle("validate", JAVA_INT, ADDRESS, JAVA_LONG,
      JAVA_BYTE, JAVA_INT, ADDRESS, JAVA_LONG, ADDRESS, JAVA_LONG);
  private static final MethodHandle INDEX = handle("index", JAVA_INT, ADDRESS, JAVA_LONG,
      JAVA_BYTE, JAVA_INT, ADDRESS, JAVA_LONG, ADDRESS, JAVA_LONG, ADDRESS, JAVA_LONG, ADDRESS,
      JAVA_LONG);
  private static final MethodHandle FIELD = handle("field", JAVA_BOOLEAN, ADDRESS, JAVA_LONG,
      ADDRESS, JAVA_LONG, JAVA_LONG, JAVA_INT, JAVA_LONG, JAVA_LONG, ADDRESS, JAVA_LONG);
  private static final MethodHandle UNESCAPE = handle("unescape_field", JAVA_LONG, ADDRESS,
      JAVA_LONG, ADDRESS, JAVA_LONG);
  private static final MethodHandle FIELD_SIZE = handle("field_size", JAVA_LONG, ADDRESS,
      JAVA_LONG, JAVA_BOOLEAN, JAVA_BYTE, JAVA_INT);
  private static final MethodHandle WRITE_FIELD = handle("write_field", JAVA_LONG, ADDRESS,
      JAVA_LONG, JAVA_BOOLEAN, JAVA_BYTE, JAVA_INT, ADDRESS, JAVA_LONG, JAVA_LONG);

  private CleverCsv() {}

  /** What is wrong, and where; everything counts from 0. */
  public static final class CsvException extends RuntimeException {
    private static final long serialVersionUID = 1L;
    /** The code of the engine ({@code CSV_*} in src/engine.clvr), or -2 for a refused formula. */
    public final int code;
    /** Byte offset in the input. */
    public final long offset;
    public final long row;
    public final long column;

    private CsvException(String message, int code, long offset, long row, long column) {
      super(message);
      this.code = code;
      this.offset = offset;
      this.row = row;
      this.column = column;
    }

    private static CsvException of(int code, MemorySegment info) {
      String what = code < ERRORS.length ? ERRORS[code] : "error " + code;
      if (code <= ARGUMENT) {
        return new CsvException(what, code, 0, 0, 0);
      }
      long offset = info.getAtIndex(JAVA_LONG, 4);
      long row = info.getAtIndex(JAVA_LONG, 5);
      long column = info.getAtIndex(JAVA_LONG, 6);
      return new CsvException(
          what + " at byte " + offset + " (record " + row + ", field " + column + ")",
          code, offset, row, column);
    }
  }

  /** Throws a {@link CsvException} if {@link #parse(byte[])} would; faster, and without a table. */
  public static void validate(byte[] data) {
    validate(data, ',', SKIP_BOM);
  }

  public static void validate(byte[] data, char delimiter, int flags) {
    byte d = delimiter(delimiter);
    try (Arena arena = Arena.ofConfined()) {
      count(copy(arena, data), d, flags, arena.allocate(JAVA_LONG, 8));
    }
  }

  /** Reads a whole input, of which the table keeps a copy; throws a {@link CsvException}. */
  public static Table parse(byte[] data) {
    return parse(data, ',', SKIP_BOM);
  }

  public static Table parse(byte[] data, char delimiter, int flags) {
    return new Table(data, delimiter(delimiter), flags);
  }

  /** The contents of a field that is given with the quotes around it. */
  public static byte[] unescape(byte[] raw) {
    try (Arena arena = Arena.ofConfined()) {
      return unescape(arena, copy(arena, raw));
    }
  }

  /** One field as CSV with commas, quoted if it has to be. */
  public static byte[] writeField(byte[] field) {
    return writeField(field, ',', 0, false);
  }

  /** One field as CSV, quoted if it has to be; {@code only}: it is the only one of its record. */
  public static byte[] writeField(byte[] field, char delimiter, int flags, boolean only) {
    byte d = delimiter(delimiter);
    try (Arena arena = Arena.ofConfined()) {
      MemorySegment in = copy(arena, field);
      long size = (long) FIELD_SIZE.invokeExact(in, in.byteSize(), only, d, flags);
      MemorySegment out = arena.allocate(size);
      long end = (long) WRITE_FIELD.invokeExact(in, in.byteSize(), only, d, flags, out, size, 0L);
      if (end == FORMULA) {
        throw new CsvException("the field is a formula", (int) FORMULA, 0, 0, 0);
      }
      if (end == NO_ROOM) {
        throw new CsvException(ERRORS[ROOM], ROOM, 0, 0, 0);
      }
      return out.asSlice(0, end).toArray(JAVA_BYTE);
    } catch (Throwable t) {
      throw rethrow(t);
    }
  }

  /** The input and four bytes a field, outside the Java heap; safe to read from many threads. */
  public static final class Table {
    private final MemorySegment data;
    private final MemorySegment ends;
    private final MemorySegment firsts; // with FLEXIBLE: the number of each record's first field
    private final int flags;
    private final long from;
    private final long fields;
    private final int records;
    private final int width;

    private Table(byte[] input, byte delimiter, int flags) {
      Arena arena = Arena.ofAuto(); // freed with the table
      this.flags = flags;
      data = copy(arena, input);
      try (Arena scratch = Arena.ofConfined()) {
        MemorySegment info = scratch.allocate(JAVA_LONG, 8);
        count(data, delimiter, flags, info);
        long most = (long) INDEX_SIZE.invokeExact(data.byteSize());
        // The engine writes whole blocks, so it wants more room than there are fields.
        long need = Math.max(info.getAtIndex(JAVA_LONG, 0), info.getAtIndex(JAVA_LONG, 1)) + 1024;
        long room = Math.min(most, need);
        MemorySegment e;
        MemorySegment f;
        int code;
        while (true) {
          e = arena.allocate(JAVA_INT, room);
          f = (flags & FLEXIBLE) != 0 ? arena.allocate(JAVA_INT, room) : MemorySegment.NULL;
          code = (int) INDEX.invokeExact(data, data.byteSize(), delimiter, flags,
              MemorySegment.NULL, 0L, e, room, f, f.byteSize() / 4, info, 8L);
          if (code != ROOM || room == most) {
            break;
          }
          room = most;
        }
        if (code != 0) {
          throw CsvException.of(code, info);
        }
        ends = e;
        firsts = f;
        fields = info.getAtIndex(JAVA_LONG, 0);
        records = Math.toIntExact(info.getAtIndex(JAVA_LONG, 1));
        width = Math.toIntExact(info.getAtIndex(JAVA_LONG, 2));
        from = info.getAtIndex(JAVA_LONG, 3);
      } catch (Throwable t) {
        throw rethrow(t);
      }
    }

    /** The number of records, the header too if there is one. */
    public int records() {
      return records;
    }

    /** The fields of every record; 0 with {@code FLEXIBLE}, see {@link #columns}. */
    public int width() {
      return width;
    }

    private long first(int row) {
      if ((flags & FLEXIBLE) == 0) {
        return (long) row * width;
      }
      return row < records ? Integer.toUnsignedLong(firsts.getAtIndex(JAVA_INT, row)) : fields;
    }

    /** The number of fields of one record. */
    public int columns(int row) {
      if (row < 0 || row >= records) {
        throw new IndexOutOfBoundsException("no record " + row);
      }
      return (int) (first(row + 1) - first(row));
    }

    /** The contents of a field, without its quotes. */
    public byte[] get(int row, int column) {
      if (column < 0 || column >= columns(row)) {
        throw new IndexOutOfBoundsException("no field " + column + " in record " + row);
      }
      try (Arena arena = Arena.ofConfined()) {
        MemorySegment span = arena.allocate(JAVA_LONG, 3);
        boolean found = (boolean) FIELD.invokeExact(data, data.byteSize(), ends, fields, from,
            flags, first(row) + column, (long) column, span, 3L);
        if (!found) {
          throw new IndexOutOfBoundsException("no field " + column + " in record " + row);
        }
        MemorySegment raw =
            data.asSlice(span.getAtIndex(JAVA_LONG, 0), span.getAtIndex(JAVA_LONG, 1));
        return span.getAtIndex(JAVA_LONG, 2) == 0
            ? raw.toArray(JAVA_BYTE)
            : CleverCsv.unescape(arena, raw);
      } catch (Throwable t) {
        throw rethrow(t);
      }
    }

    /** {@link #get} as UTF-8. */
    public String getString(int row, int column) {
      return new String(get(row, column), StandardCharsets.UTF_8);
    }

    /** The fields of one record. */
    public List<byte[]> row(int row) {
      int n = columns(row);
      List<byte[]> out = new ArrayList<>(n);
      for (int column = 0; column < n; column++) {
        out.add(get(row, column));
      }
      return out;
    }
  }

  private static byte delimiter(char c) {
    if (c > 127 || c == '"' || c == '\r' || c == '\n') {
      throw new CsvException(ERRORS[ARGUMENT], ARGUMENT, 0, 0, 0);
    }
    return (byte) c;
  }

  private static MemorySegment copy(Arena arena, byte[] bytes) {
    MemorySegment out = arena.allocate(bytes.length);
    MemorySegment.copy(bytes, 0, out, JAVA_BYTE, 0, bytes.length);
    return out;
  }

  private static void count(MemorySegment data, byte delimiter, int flags, MemorySegment info) {
    int code;
    try {
      code = (int) VALIDATE.invokeExact(data, data.byteSize(), delimiter, flags,
          MemorySegment.NULL, 0L, info, 8L);
    } catch (Throwable t) {
      throw rethrow(t);
    }
    if (code != 0) {
      throw CsvException.of(code, info);
    }
  }

  private static byte[] unescape(Arena arena, MemorySegment raw) {
    MemorySegment out = arena.allocate(raw.byteSize());
    try {
      long n = (long) UNESCAPE.invokeExact(raw, raw.byteSize(), out, out.byteSize());
      return out.asSlice(0, n).toArray(JAVA_BYTE);
    } catch (Throwable t) {
      throw rethrow(t);
    }
  }

  /** The engine throws nothing; what comes out of a handle is unchecked. */
  private static RuntimeException rethrow(Throwable t) {
    if (t instanceof Error e) {
      throw e;
    }
    return t instanceof RuntimeException e ? e : new IllegalStateException(t);
  }

  private static MethodHandle handle(String name, MemoryLayout answer, MemoryLayout... arguments) {
    MemorySegment f = LIBRARY.find("clever_csv_" + name)
        .orElseThrow(() -> new UnsatisfiedLinkError("libclever_csv has no clever_csv_" + name));
    return Linker.nativeLinker().downcallHandle(f, FunctionDescriptor.of(answer, arguments));
  }

  private static SymbolLookup load() {
    String path = System.getProperty("clever.csv.library", System.getenv("CLEVER_CSV_LIB"));
    if (path != null && !path.isEmpty()) {
      return SymbolLookup.libraryLookup(Path.of(path), Arena.global());
    }
    String os = System.getProperty("os.name").startsWith("Mac") ? "darwin" : "linux";
    String arch = switch (System.getProperty("os.arch")) {
      case "aarch64", "arm64" -> "arm64";
      case "amd64", "x86_64" -> "x86_64";
      case String other -> other;
    };
    String name = System.mapLibraryName("clever_csv");
    String resource = "/META-INF/native/" + os + "-" + arch + "/" + name;
    try (InputStream in = CleverCsv.class.getResourceAsStream(resource)) {
      if (in == null) {
        return SymbolLookup.libraryLookup(name, Arena.global());
      }
      Path file = Files.createTempFile("clever_csv", name);
      file.toFile().deleteOnExit();
      Files.copy(in, file, StandardCopyOption.REPLACE_EXISTING);
      return SymbolLookup.libraryLookup(file, Arena.global());
    } catch (IOException e) {
      throw new UncheckedIOException(e);
    }
  }
}
