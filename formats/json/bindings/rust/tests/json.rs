use clever_json::{is_valid, minify, parse, validate, Kind};

const TEXT: &str = r#"{"a": [1, -2, 18446744073709551615, 1.5e300, true, false, null],
 "b": {"é\n": "x\u00e9\ud83d\ude00", "": {}}, "c/d": [], "e~f": [[[]], {"k": [0]}]}"#;

#[test]
fn validity() {
    for s in [TEXT, "1", "\"\"", " [ ] "] {
        assert_eq!(validate(s.as_bytes()), Ok(s));
    }
    let deep = |n| format!("{}{}", "[".repeat(n), "]".repeat(n));
    assert!(is_valid(deep(1024).as_bytes()));
    let cases: [(&[u8], u64); 11] = [
        (b"", 8), (b"[1,]", 8), (b"{} {}", 8), (b"\"a", 7), (b"\"\\x\"", 5), (b"01", 9), (b"1e999", 10),
        (b"nul", 11), (b"\"\\ud800\"", 6), (b"\"\xff\"", 3), (deep(1025).leak().as_bytes(), 12),
    ];
    for (s, code) in cases {
        assert_eq!(validate(s).unwrap_err().code, code);
        assert_eq!(parse(s).err().unwrap().code, code);
    }
}

#[test]
fn query() {
    let doc = parse(TEXT.as_bytes()).unwrap();
    let root = doc.root();
    assert_eq!(root.kind(), Kind::Object);
    assert_eq!(root.members().map(|(k, _)| k).collect::<Vec<_>>(), ["a", "b", "c/d", "e~f"]);
    let a = root.get("a").unwrap();
    assert_eq!(a.elements().count(), 7);
    assert_eq!(a.at(0).unwrap().as_u64(), Some(1));
    assert_eq!((a.at(1).unwrap().as_i64(), a.at(1).unwrap().as_u64()), (Some(-2), None));
    assert_eq!((a.at(2).unwrap().as_i64(), a.at(2).unwrap().as_u64()), (None, Some(u64::MAX)));
    assert_eq!(a.at(3).unwrap().as_f64(), Some(1.5e300));
    assert_eq!(a.at(4).unwrap().as_bool(), Some(true));
    assert!(a.at(6).unwrap().is_null());
    assert!(a.at(7).is_none() && a.get("x").is_none() && root.at(0).is_none());
    assert_eq!(root.get("b").unwrap().get("é\n").unwrap().as_str(), Some("xé😀"));
    assert_eq!(doc.pointer("/e~0f/1/k/0").unwrap().as_i64(), Some(0));
    assert_eq!(doc.pointer("/c~1d").unwrap().elements().count(), 0);
    assert_eq!(doc.pointer("").unwrap().kind(), Kind::Object);
    assert!(doc.pointer("/a/7").is_none() && doc.pointer("a").is_none());
    assert_eq!(format!("{:?}", a), "[1, -2, 18446744073709551615, 1.5e300, true, false, null]");
}

#[test]
fn text() {
    assert_eq!(minify(b" { \"a b\" : [ 1 , 2 ] } ").unwrap(), b"{\"a b\":[1,2]}");
    assert_eq!(minify(b"").unwrap(), b"");
    assert_eq!(minify(b"\"a").unwrap_err().code, 7);
    let doc = parse(b" [1.0, \"\\u00e9\", {\"k\": -0.5}] ").unwrap();
    assert_eq!(String::from_utf8(doc.to_json()).unwrap(), "[1.0,\"é\",{\"k\":-0.5}]");
}
