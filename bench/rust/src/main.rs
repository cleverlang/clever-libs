// The rows of bench/rows.tsv on Rust's regex crate (regex::bytes, Unicode mode off, the
// same semantics clever-regex implements), with bench/c/bench.c's method and output:
// one untimed run, timed runs until MS milliseconds (at least 3, at most 10000), best and
// median.
//   rxbench [-u] ROWS CORPUSDIR MS [ROW-PREFIX]
// -u: regex::Regex (Regex::new, Unicode mode, on &str: the corpus checked as UTF-8 once).
use regex::bytes::{Regex, RegexBuilder};
use std::collections::HashMap;
use std::time::Instant;

fn build(p: &str) -> Option<Regex> {
    RegexBuilder::new(p).unicode(false).build().ok()
}

fn run_str(re: &regex::Regex, kind: &str, h: &str) -> (u64, u64) {
    match kind {
        "count" => (re.find_iter(h).count() as u64, 0),
        "ismatch" => (re.is_match(h) as u64, 0),
        "spans" => {
            let mut n = 0u64;
            let mut sum = 0u64;
            for m in re.find_iter(h) {
                n += 1;
                sum += (m.start() + m.end()) as u64;
            }
            (n, sum)
        }
        _ => {
            let mut n = 0u64;
            let mut sum = 0u64;
            for caps in re.captures_iter(h) {
                n += 1;
                for g in caps.iter().flatten() {
                    sum += (g.end() - g.start()) as u64;
                }
            }
            (n, sum)
        }
    }
}

// One engine, either API: the bytes regex (Unicode off) or regex::Regex.
enum Re {
    B(Regex),
    S(regex::Regex),
}

fn build_any(p: &str, unicode: bool) -> Option<Re> {
    if unicode { regex::Regex::new(p).ok().map(Re::S) } else { build(p).map(Re::B) }
}

fn run_any(re: &Re, kind: &str, h: &[u8], hs: &str) -> (u64, u64) {
    match re {
        Re::B(r) => run(r, kind, h),
        Re::S(r) => run_str(r, kind, hs),
    }
}

fn run(re: &Regex, kind: &str, h: &[u8]) -> (u64, u64) {
    match kind {
        "count" => (re.find_iter(h).count() as u64, 0),
        "ismatch" => (re.is_match(h) as u64, 0),
        "spans" => {
            let mut n = 0u64;
            let mut sum = 0u64;
            for m in re.find_iter(h) {
                n += 1;
                sum += (m.start() + m.end()) as u64;
            }
            (n, sum)
        }
        _ => {
            let mut n = 0u64;
            let mut sum = 0u64;
            for caps in re.captures_iter(h) {
                n += 1;
                for g in caps.iter().flatten() {
                    sum += (g.end() - g.start()) as u64;
                }
            }
            (n, sum)
        }
    }
}

fn main() {
    let mut a: Vec<String> = std::env::args().collect();
    let unicode = a.get(1).map(|s| s == "-u").unwrap_or(false);
    if unicode {
        a.remove(1);
    }
    let rows = std::fs::read_to_string(&a[1]).expect("rows");
    let dir = &a[2];
    let ms: f64 = a[3].parse().unwrap();
    let prefix = a.get(4).map(|s| s.as_str()).unwrap_or("");
    let mut corpora: HashMap<String, Vec<u8>> = HashMap::new();
    for line in rows.lines() {
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        let f: Vec<&str> = line.splitn(4, '\t').collect();
        if f.len() < 4 || !f[0].starts_with(prefix) {
            continue;
        }
        let (name, kind, cname, pat) = (f[0], f[1], f[2], f[3]);
        let h = corpora
            .entry(cname.to_string())
            .or_insert_with(|| {
                if let Some(n) = cname.strip_prefix("a*") {
                    vec![b'a'; n.parse().unwrap()]
                } else if cname == "-" {
                    vec![]
                } else {
                    std::fs::read(format!("{}/{}", dir, cname)).expect("corpus")
                }
            })
            .clone();
        let hs: String = if unicode { String::from_utf8(h.clone()).expect("a UTF-8 corpus") } else { String::new() };
        let mut times = Vec::new();
        let deadline = Instant::now() + std::time::Duration::from_secs_f64(ms / 1000.0);
        let mut res = (0u64, 0u64);
        let mut status = "ok";
        if kind == "compile" {
            while times.len() < 10000 && (times.len() < 3 || Instant::now() < deadline) {
                let t = Instant::now();
                let ok = build_any(pat, unicode).is_some();
                times.push(t.elapsed().as_nanos() as u64);
                if !ok {
                    status = "error";
                    break;
                }
            }
            res.0 = (status == "ok") as u64;
        } else {
            match build_any(pat, unicode) {
                None => status = "error",
                Some(re) => {
                    res = run_any(&re, kind, &h, &hs);
                    // a sample is `batch` runs, enough for 20 us (bench.c's rule)
                    let mut batch = 1u64;
                    loop {
                        let t = Instant::now();
                        for _ in 0..batch {
                            std::hint::black_box(run_any(&re, kind, &h, &hs));
                        }
                        if t.elapsed().as_nanos() >= 20_000 || batch >= 1 << 20 {
                            break;
                        }
                        batch *= 2;
                    }
                    while times.len() < 10000 && (times.len() < 3 || Instant::now() < deadline) {
                        let t = Instant::now();
                        let mut r2 = res;
                        for _ in 0..batch {
                            r2 = std::hint::black_box(run_any(&re, kind, &h, &hs));
                        }
                        times.push(t.elapsed().as_nanos() as u64 / batch);
                        assert_eq!(r2.0, res.0);
                    }
                }
            }
        }
        times.sort();
        let (best, med) = if times.is_empty() { (0, 0) } else { (times[0], times[times.len() / 2]) };
        println!("{}\trust-regex\t{}\t{}\t{}\t{}\t{}\t{}", name, res.0, res.1, best, med, h.len(), status);
    }
}
