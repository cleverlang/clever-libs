use clever_utf8::{count, is_valid, utf16_len, validate, Error};

#[test]
fn valid() {
    for s in ["", "abc", "aé€😀", "\0", "\u{10ffff}", &"é".repeat(1000)] {
        assert_eq!(validate(s.as_bytes()), Ok(s));
        assert_eq!(count(s.as_bytes()), Ok(s.chars().count()));
        assert_eq!(utf16_len(s.as_bytes()), Ok(s.encode_utf16().count()));
    }
}

#[test]
fn invalid() {
    let cases: [(&[u8], u64, usize); 6] = [
        (b"ab\xff", 1, 2),
        (b"\xe2\x82", 2, 0),
        (b"a\x80", 3, 1),
        (b"\xc0\xaf", 4, 0),
        (b"\xf4\x90\x80\x80", 5, 0),
        (b"xyz\xed\xa0\x80", 6, 3),
    ];
    for (src, code, position) in cases {
        let e = Error { code, position };
        assert!(!is_valid(src));
        assert_eq!(validate(src), Err(e));
        assert_eq!(count(src), Err(e));
        assert_eq!(utf16_len(src), Err(e));
    }
}

#[test]
fn against_std() {
    let base = "aé€😀 plain text, then ünï".as_bytes();
    for i in 0..base.len() {
        for b in 0..=255 {
            let mut v = base.to_vec();
            v[i] = b;
            match std::str::from_utf8(&v) {
                Ok(s) => assert_eq!(count(&v), Ok(s.chars().count())),
                Err(e) => assert_eq!(count(&v).unwrap_err().position, e.valid_up_to()),
            }
        }
    }
}
