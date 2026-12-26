// CSV (RFC 4180) by the CleverLang engine, over the C ABI of libclever_csv.
//
//     let t = try Csv.parse(Array("id,note\n1,\"a, \"\"b\"\"\"\n".utf8))
//     t.string(1, 1)   // a, "b"

import CCleverCsv

/// What is wrong, and where; everything counts from 0.
public struct CsvError: Error, Equatable, CustomStringConvertible {
  public enum Kind: Equatable, Sendable {
    case delimiter, unterminatedQuote, unexpectedQuote, invalidAfterQuote, inconsistentWidth
    case invalidUTF8, inputTooLarge
    /// `Csv.writeField` with `.rejectFormulas`.
    case formula
    /// A code of the engine that these bindings do not expect.
    case other(UInt32)
  }

  public let kind: Kind
  /// Byte offset in the input.
  public let offset: Int
  public let row: Int
  public let column: Int

  init(_ kind: Kind) {
    (self.kind, offset, row, column) = (kind, 0, 0, 0)
  }

  init(code: UInt32, info: [UInt64]) {
    switch code {
    case 2: kind = .delimiter
    case 3: kind = .unterminatedQuote
    case 4: kind = .unexpectedQuote
    case 5: kind = .invalidAfterQuote
    case 6: kind = .inconsistentWidth
    case 7: kind = .invalidUTF8
    case 11: kind = .inputTooLarge
    default: kind = .other(code)
    }
    (offset, row, column) = (Int(info[4]), Int(info[5]), Int(info[6]))
  }

  public var description: String {
    switch kind {
    case .delimiter: return "this byte cannot be a delimiter"
    case .formula: return "the field is a formula"
    default: return "\(kind) at byte \(offset) (record \(row), field \(column))"
    }
  }
}

public enum Csv {
  public struct ReadOptions: OptionSet, Sendable {
    public let rawValue: UInt32
    public init(rawValue: UInt32) { self.rawValue = rawValue }
    /// Quotes inside unquoted fields and bytes after a closing quote are let through.
    public static let lenient = ReadOptions(rawValue: 1)
    /// Records may have different widths.
    public static let flexible = ReadOptions(rawValue: 2)
    /// Blank lines are no records.
    public static let skipBlankLines = ReadOptions(rawValue: 4)
    public static let skipBOM = ReadOptions(rawValue: 8)
    /// The input must be UTF-8.
    public static let requireUTF8 = ReadOptions(rawValue: 16)
  }

  public struct WriteOptions: OptionSet, Sendable {
    public let rawValue: UInt32
    public init(rawValue: UInt32) { self.rawValue = rawValue }
    public static let quoteAll = WriteOptions(rawValue: 2)
    /// A field that a spreadsheet would run is an error.
    public static let rejectFormulas = WriteOptions(rawValue: 4)
    /// A field that a spreadsheet would run gets a ' before it.
    public static let prefixFormulas = WriteOptions(rawValue: 8)
  }

  public static let comma = UInt8(ascii: ",")

  static func count(_ data: [UInt8], _ delimiter: UInt8, _ options: ReadOptions) throws -> [UInt64] {
    var info = [UInt64](repeating: 0, count: 8)
    let code = clever_csv_validate(
      data, UInt64(data.count), delimiter, options.rawValue, nil, 0, &info, 8)
    if code != 0 { throw CsvError(code: code, info: info) }
    return info
  }

  /// Throws a `CsvError` if `parse` would; faster, and without a table.
  public static func validate(
    _ data: [UInt8], delimiter: UInt8 = comma, options: ReadOptions = .skipBOM
  ) throws {
    _ = try count(data, delimiter, options)
  }

  /// Reads a whole input; throws a `CsvError`.
  public static func parse(
    _ data: [UInt8], delimiter: UInt8 = comma, options: ReadOptions = .skipBOM
  ) throws -> Table {
    try Table(data, delimiter, options)
  }

  /// The contents of a field that is given with the quotes around it.
  public static func unescape(_ raw: [UInt8]) -> [UInt8] {
    [UInt8](unsafeUninitializedCapacity: raw.count) { out, n in
      n = Int(clever_csv_unescape_field(raw, UInt64(raw.count), out.baseAddress, UInt64(raw.count)))
    }
  }

  /// One field as CSV, quoted if it has to be. `only`: it is the only one of its record.
  public static func writeField(
    _ field: [UInt8], delimiter: UInt8 = comma, options: WriteOptions = [], only: Bool = false
  ) throws -> [UInt8] {
    if delimiter > 127 || [34, 10, 13].contains(delimiter) { throw CsvError(.delimiter) }
    let n = UInt64(field.count)
    let size = clever_csv_field_size(field, n, only, delimiter, options.rawValue)
    var out = [UInt8](repeating: 0, count: Int(size))
    let end = clever_csv_write_field(field, n, only, delimiter, options.rawValue, &out, size, 0)
    if end == UInt64.max - 1 { throw CsvError(.formula) }
    if end == UInt64.max { throw CsvError(.other(1)) }
    out.removeLast(out.count - Int(end))
    return out
  }

  /// The input and four bytes a field.
  public struct Table: Sendable {
    private let data: [UInt8]
    private let options: ReadOptions
    private let ends: [UInt32]
    /// With `.flexible`: the number of the first field of each record.
    private let firsts: [UInt32]
    private let from: UInt64
    /// The number of records, the header too if there is one.
    public let records: Int
    /// The fields of every record; 0 with `.flexible`, see `columns`.
    public let width: Int

    init(_ data: [UInt8], _ delimiter: UInt8, _ options: ReadOptions) throws {
      var info = try Csv.count(data, delimiter, options)
      let n = UInt64(data.count)
      let most = Int(clever_csv_index_size(n))
      let flexible = options.contains(.flexible)
      // The engine writes whole blocks, so it wants more room than there are fields.
      var room = min(most, Int(max(info[0], info[1])) + 1024)
      while true {
        var ends = [UInt32](repeating: 0, count: room)
        var firsts = [UInt32](repeating: 0, count: flexible ? room : 0)
        let code = clever_csv_index(
          data, n, delimiter, options.rawValue, nil, 0, &ends, UInt64(room),
          &firsts, UInt64(firsts.count), &info, 8)
        if code == 1 && room < most {
          room = most
          continue
        }
        if code != 0 { throw CsvError(code: code, info: info) }
        ends.removeLast(room - Int(info[0]))
        if flexible { firsts.removeLast(room - Int(info[1])) }
        (self.data, self.options, self.ends, self.firsts) = (data, options, ends, firsts)
        (records, width, from) = (Int(info[1]), Int(info[2]), info[3])
        return
      }
    }

    private func first(_ row: Int) -> Int {
      if !options.contains(.flexible) { return row * width }
      return row < records ? Int(firsts[row]) : ends.count
    }

    /// The number of fields of one record; 0 when there is no such record.
    public func columns(_ row: Int) -> Int {
      row >= 0 && row < records ? first(row + 1) - first(row) : 0
    }

    /// The contents of a field, without its quotes; nil when there is none.
    public func get(_ row: Int, _ column: Int) -> [UInt8]? {
      guard column >= 0, column < columns(row) else { return nil }
      var span: [UInt64] = [0, 0, 0]
      guard clever_csv_field(
        data, UInt64(data.count), ends, UInt64(ends.count), from, options.rawValue,
        UInt64(first(row) + column), UInt64(column), &span, 3)
      else { return nil }
      let raw = Array(data[Int(span[0])..<Int(span[0] + span[1])])
      return span[2] == 0 ? raw : Csv.unescape(raw)
    }

    /// `get` as text; what is not UTF-8 is replaced.
    public func string(_ row: Int, _ column: Int) -> String? {
      get(row, column).map { String(decoding: $0, as: UTF8.self) }
    }
  }
}
