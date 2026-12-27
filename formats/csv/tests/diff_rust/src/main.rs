//! Development harness for tests/differential.py: reads its case lines (tests/driver/model.py)
//! and prints what the `csv` crate makes of each. Only the delimiter and the input are used;
//! the crate has no strict mode, so the comparison is with lenient, flexible parsing that
//! skips blank lines.

use std::io::{BufRead, Write};

fn hex(b: &[u8], out: &mut String) {
    for x in b {
        out.push_str(&format!("{x:02x}"));
    }
}

fn unhex(s: &str) -> Vec<u8> {
    (0..s.len() / 2)
        .map(|i| u8::from_str_radix(&s[2 * i..2 * i + 2], 16).unwrap())
        .collect()
}

fn main() {
    let stdout = std::io::stdout();
    let mut stdout = stdout.lock();
    for line in std::io::stdin().lock().lines() {
        let line = line.unwrap();
        let words: Vec<&str> = line.split(' ').collect();
        let input = unhex(words[6]);
        let mut reader = csv::ReaderBuilder::new()
            .delimiter(words[1].parse().unwrap())
            .has_headers(false)
            .flexible(true)
            .from_reader(&input[..]);
        let mut out = String::from("OK ");
        for record in reader.byte_records() {
            match record {
                Ok(record) => {
                    out.push('[');
                    for (i, field) in record.iter().enumerate() {
                        if i > 0 {
                            out.push(',');
                        }
                        out.push('x');
                        hex(field, &mut out);
                    }
                    out.push(']');
                }
                Err(_) => {
                    out = String::from("E Rust 0 0 0");
                    break;
                }
            }
        }
        writeln!(stdout, "{out}").unwrap();
    }
}
