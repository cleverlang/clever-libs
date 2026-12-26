// A plain program, so that the test needs nothing but swiftc (tests/bindings.sh).
import CleverCsv

func check(_ ok: Bool, _ what: String) {
  if !ok { fatalError(what) }
}

func failure(_ body: () throws -> Void) -> CsvError? {
  do { try body() } catch { return error as? CsvError }
  return nil
}

let t = try Csv.parse(Array("\u{feff}id,note\r\n1,\"a, \"\"b\"\"\"\r\n2,é\r\n".utf8))
check(t.records == 3 && t.width == 2, "size")
check(t.string(0, 0) == "id" && t.string(1, 1) == "a, \"b\"" && t.string(2, 1) == "é", "fields")
check(t.get(3, 0) == nil && t.get(0, 2) == nil && t.get(-1, 0) == nil && t.get(0, -1) == nil, "outside")
check(try Csv.parse([]).records == 0, "empty")
let many = Array(String(repeating: ",,,\n", count: 100_000).utf8)
check(try Csv.parse(many).records == 100_000, "many fields")

let f = try Csv.parse(
  Array("a\n\n1;2;3\n\n4;5".utf8), delimiter: 59, options: [.flexible, .skipBlankLines])
check((0..<3).map(f.columns) == [1, 3, 2] && f.string(2, 1) == "5", "flexible")

let bad = Array("a,b\n1,\"2\"x\n".utf8)
for e in [failure { try Csv.validate(bad) }, failure { _ = try Csv.parse(bad) }] {
  check(e?.kind == .invalidAfterQuote && e?.offset == 9 && e?.row == 1 && e?.column == 1, "error")
}
check(failure { try Csv.validate(Array("a,b\n1,2\n".utf8)) } == nil, "valid")
check(failure { try Csv.validate(bad, delimiter: 34) }?.kind == .delimiter, "delimiter")

check(Csv.unescape(Array("\"b \"\"c\"\"\"".utf8)) == Array("b \"c\"".utf8), "unescape")
check(try Csv.writeField(Array("a \"b\"".utf8)) == Array("\"a \"\"b\"\"\"".utf8), "quoted")
check(try Csv.writeField([], only: true) == Array("\"\"".utf8), "alone")
check(try Csv.writeField(Array("=1".utf8), options: .prefixFormulas) == Array("'=1".utf8), "prefix")
check(failure { _ = try Csv.writeField(Array("=1".utf8), options: .rejectFormulas) }?.kind == .formula, "formula")
print("ok swift")
