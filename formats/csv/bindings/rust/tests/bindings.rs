use clever_csv::*;
use std::borrow::Cow;

#[test]
fn reads() {
    let t = Table::parse(b"\xef\xbb\xbfid,note\r\n1,\"a, \"\"b\"\"\"\r\n2,\"x\"\r\n").unwrap();
    assert_eq!((t.records(), t.width()), (3, 2));
    assert_eq!(t.get(0, 0).as_deref(), Some(&b"id"[..]));
    assert_eq!(t.get(1, 1).as_deref(), Some(&b"a, \"b\""[..]));
    assert!(matches!(t.get(2, 1), Some(Cow::Borrowed(b"x"))));
    assert_eq!((t.get(3, 0), t.get(0, 2)), (None, None));
    assert_eq!(Table::parse(b"").unwrap().records(), 0);
}

#[test]
fn options() {
    let t = Table::parse_with(b"a\n\n1;2;3\n\n4;5", b';', FLEXIBLE | SKIP_BLANK).unwrap();
    let rows: Vec<Vec<_>> = (0..t.records()).map(|r| t.row(r).map(Cow::into_owned).collect()).collect();
    assert_eq!(rows, [vec![b"a".to_vec()], vec![b"1".to_vec(), b"2".to_vec(), b"3".to_vec()], vec![b"4".to_vec(), b"5".to_vec()]]);
}

#[test]
fn many_fields() {
    let input = b",,,\n".repeat(100_000);
    let t = Table::parse(&input).unwrap();
    assert_eq!((t.records(), t.width()), (100_000, 4));
    assert_eq!(t.get(99_999, 3).as_deref(), Some(&b""[..]));
}

#[test]
fn errors() {
    let bad = b"a,b\n1,\"2\"x\n";
    let e = CsvError { kind: ErrorKind::InvalidAfterQuote, offset: 9, row: 1, column: 1 };
    assert_eq!(validate(bad), Err(e));
    assert_eq!(Table::parse(bad).unwrap_err(), e);
    assert_eq!(e.to_string(), "invalid byte after a quote at byte 9 (record 1, field 1)");
    assert_eq!(validate_with(b"a", b'"', 0).unwrap_err().kind, ErrorKind::Delimiter);
    assert_eq!(validate(b"a,b\n1,2\n"), Ok(()));
}

#[test]
fn fields() {
    assert_eq!(unescape(b"\"b \"\"c\"\"\""), b"b \"c\"");
    assert_eq!(write_field(b"a \"b\"", b',', 0, false).unwrap(), b"\"a \"\"b\"\"\"");
    assert_eq!(write_field(b"", b',', 0, true).unwrap(), b"\"\"");
    assert_eq!(write_field(b"=1", b',', FORMULA_PREFIX, false).unwrap(), b"'=1");
    assert_eq!(write_field(b"=1", b',', FORMULA_REJECT, false).unwrap_err().kind, ErrorKind::Formula);
    assert_eq!(write_field(b"a", b'\n', 0, false).unwrap_err().kind, ErrorKind::Delimiter);
}
