// The differential oracle: Rust's regex crate decides what every case must give.
// clever-regex never sees this code; its harnesses only read the files written here.
//
//   oracle gen SEED N            N random cases (valid and malformed patterns) with verdicts
//   oracle ugen SEED N           N random Unicode cases (the three modes below)
//   oracle expect FILE           the cases of a hand-written file with verdicts
//   oracle uclass FILE           per pattern of FILE (one per line, Unicode mode): the exact
//                                set of scalar values regex-syntax gives it (table checks)
//
// Output: one line per case, `hex(pattern) \t flags \t hex(haystack) \t verdict`, where the
// verdict is `ERR`, `BIG` (Rust's CompiledTooBig: a size limit, counted apart), `UNSPEC \t
// groups` (UTF-8 mode, a haystack that is not UTF-8 and a pattern that can match the empty
// string: unspecified in regex-automata, so only compiling and the group count are checked) or
// `OK \t groups \t is_match \t count \t captures`: the captures of the first 64 matches of
// captures_iter, `;`-separated, each `|`-separated groups `s,e` or `-`.
// flags: 1 i, 2 m, 4 s, 8 U, 16 x; 32 Unicode on; 64 UTF-8 mode (regex::Regex). The modes:
//   0   regex::bytes, unicode(false)          (Round 1 and 2)
//   32  regex::bytes, unicode(true)           any haystack
//   96  regex::Regex (unicode(true), UTF-8)   UTF-8 haystacks; other haystacks through
//       regex-automata's meta::Regex built exactly as regex::Regex builds it (utf8_empty and
//       syntax utf8 on, the same limits), which is what regex::Regex runs
//   64  regex::Regex with unicode(false)
//
// Hand-written files: `pattern \t haystack [\t flags]` per line, `#` comments; in the
// haystack \n \t \r \\ \xHH are escapes (patterns are taken verbatim).

use regex::bytes::RegexBuilder;
use regex_automata::{meta, util::syntax, MatchKind};
use std::io::{BufRead, Write};

fn hex(b: &[u8]) -> String {
    let mut s = String::with_capacity(b.len() * 2 + 1);
    for x in b {
        s.push_str(&format!("{:02x}", x));
    }
    if s.is_empty() {
        s.push('-');
    }
    s
}

// The fields after the verdict OK from one engine's answers.
fn ok_line(ng: usize, is_match: bool, count: usize, caps: Vec<String>) -> String {
    let caps = if caps.is_empty() { "-".to_string() } else { caps.join(";") };
    format!("OK\t{}\t{}\t{}\t{}", ng, is_match as u32, count, caps)
}

fn span_list(ng: usize, get: &dyn Fn(usize) -> Option<(usize, usize)>) -> String {
    let mut g = Vec::new();
    for i in 0..ng {
        match get(i) {
            Some((s, e)) => g.push(format!("{},{}", s, e)),
            None => g.push("-".to_string()),
        }
    }
    g.join("|")
}

fn verdict(pat: &str, flags: u32, hay: &[u8]) -> String {
    let uni = flags & 32 != 0;
    if flags & 64 != 0 {
        // regex::Regex (UTF-8 mode)
        if let Ok(h) = std::str::from_utf8(hay) {
            let re = regex::RegexBuilder::new(pat)
                .unicode(uni)
                .case_insensitive(flags & 1 != 0)
                .multi_line(flags & 2 != 0)
                .dot_matches_new_line(flags & 4 != 0)
                .swap_greed(flags & 8 != 0)
                .ignore_whitespace(flags & 16 != 0)
                .build();
            let re = match re {
                Ok(r) => r,
                Err(regex::Error::CompiledTooBig(_)) => return "BIG".to_string(),
                Err(_) => return "ERR".to_string(),
            };
            let ng = re.captures_len();
            let mut out = Vec::new();
            for caps in re.captures_iter(h).take(64) {
                out.push(span_list(ng, &|i| caps.get(i).map(|m| (m.start(), m.end()))));
            }
            return ok_line(ng, re.is_match(h), re.find_iter(h).count(), out);
        }
        // not UTF-8: the meta regex regex::Regex wraps, on the bytes. When the pattern can
        // match the empty string its behavior is unspecified there (utf8_empty's docs: its
        // engines can disagree, is_match with find): UNSPEC, only the compile verdict and
        // the group count are compared
        let metac = meta::Config::new()
            .nfa_size_limit(Some(10 * (1 << 20)))
            .hybrid_cache_capacity(2 * (1 << 20))
            .match_kind(MatchKind::LeftmostFirst)
            .utf8_empty(true);
        let syntaxc = syntax::Config::new()
            .utf8(true)
            .unicode(uni)
            .case_insensitive(flags & 1 != 0)
            .multi_line(flags & 2 != 0)
            .dot_matches_new_line(flags & 4 != 0)
            .swap_greed(flags & 8 != 0)
            .ignore_whitespace(flags & 16 != 0);
        let re = match meta::Builder::new().configure(metac).syntax(syntaxc).build(pat) {
            Ok(r) => r,
            Err(e) if e.size_limit().is_some() => return "BIG".to_string(),
            Err(_) => return "ERR".to_string(),
        };
        let ng = re.captures_len();
        let can_be_empty = regex_syntax::ParserBuilder::new()
            .utf8(true)
            .unicode(uni)
            .case_insensitive(flags & 1 != 0)
            .multi_line(flags & 2 != 0)
            .dot_matches_new_line(flags & 4 != 0)
            .swap_greed(flags & 8 != 0)
            .ignore_whitespace(flags & 16 != 0)
            .build()
            .parse(pat)
            .map(|h| h.properties().minimum_len().map_or(true, |m| m == 0))
            .unwrap_or(true);
        if can_be_empty {
            return format!("UNSPEC\t{}", ng);
        }
        let mut out = Vec::new();
        for caps in re.captures_iter(hay).take(64) {
            out.push(span_list(ng, &|i| caps.get_group(i).map(|s| (s.start, s.end))));
        }
        return ok_line(ng, re.is_match(hay), re.find_iter(hay).count(), out);
    }
    let re = RegexBuilder::new(pat)
        .unicode(uni)
        .case_insensitive(flags & 1 != 0)
        .multi_line(flags & 2 != 0)
        .dot_matches_new_line(flags & 4 != 0)
        .swap_greed(flags & 8 != 0)
        .ignore_whitespace(flags & 16 != 0)
        .build();
    let re = match re {
        Ok(r) => r,
        Err(regex::Error::CompiledTooBig(_)) => return "BIG".to_string(),
        Err(_) => return "ERR".to_string(),
    };
    let ng = re.captures_len();
    let mut out = Vec::new();
    for caps in re.captures_iter(hay).take(64) {
        out.push(span_list(ng, &|i| caps.get(i).map(|m| (m.start(), m.end()))));
    }
    ok_line(ng, re.is_match(hay), re.find_iter(hay).count(), out)
}

fn line(pat: &str, flags: u32, hay: &[u8]) -> String {
    format!("{}\t{}\t{}\t{}", hex(pat.as_bytes()), flags, hex(hay), verdict(pat, flags, hay))
}

// ---------------------------------------------------------------- generator

struct Gen {
    s: u64,
    names: u32,
}

impl Gen {
    fn next(&mut self) -> u64 {
        // splitmix64
        self.s = self.s.wrapping_add(0x9E3779B97F4A7C15);
        let mut z = self.s;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58476D1CE4E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D049BB133111EB);
        z ^ (z >> 31)
    }
    fn below(&mut self, n: u64) -> u64 {
        self.next() % n
    }
    fn pick<'a>(&mut self, xs: &[&'a str]) -> &'a str {
        xs[self.below(xs.len() as u64) as usize]
    }

    fn class(&mut self, depth: u32) -> String {
        let mut s = String::from("[");
        if self.below(3) == 0 {
            s.push('^');
        }
        let n = 1 + self.below(3);
        for _ in 0..n {
            match self.below(12) {
                0..=3 => s.push_str(self.pick(&["a", "b", "c", "x", "A", "_", "-", "]", ".", "\\]", "\\-", "\\n", " "])),
                4..=6 => s.push_str(self.pick(&["a-c", "b-d", "A-Z", "0-9", "a-z", "!-/", "\\x00-\\x7f", "\\x80-\\xff"])),
                7 => s.push_str(self.pick(&["\\d", "\\w", "\\s", "\\D", "\\W", "\\S"])),
                8 => s.push_str(self.pick(&["[:alpha:]", "[:digit:]", "[:^alpha:]", "[:space:]", "[:word:]", "[:punct:]"])),
                9 if depth < 2 => {
                    let inner = self.class(depth + 1);
                    s.push_str(&inner);
                }
                10 if depth < 2 => {
                    s.push_str(self.pick(&["&&", "--", "~~"]));
                    s.push_str(self.pick(&["a", "b-c", "\\w", "[ab]", "[^c]"]));
                }
                _ => s.push_str(self.pick(&["a", "b", "c"])),
            }
        }
        s.push(']');
        s
    }

    fn atom(&mut self, depth: u32) -> String {
        let r = self.below(if depth >= 3 { 70 } else { 100 });
        match r {
            0..=29 => self.pick(&["a", "b", "c", "a", "b", "ab", "x", "A", "_", " ", "1"]).to_string(),
            30..=33 => ".".to_string(),
            34..=39 => self
                .pick(&["\\d", "\\w", "\\s", "\\D", "\\W", "\\S", "\\.", "\\x61", "\\x{62}", "\\n", "\\t", "\\-", "\\*", "\\u0063", "\\xff", "\\x{e9}", "é"])
                .to_string(),
            40..=49 => self.class(0),
            50..=56 => self
                .pick(&["^", "$", "\\b", "\\B", "\\A", "\\z", "\\<", "\\>", "\\b{start}", "\\b{end}", "\\b{start-half}", "\\b{end-half}"])
                .to_string(),
            57..=59 => self.pick(&["(?i)", "(?m)", "(?s)", "(?U)", "(?-i)", "(?i-s)", "(?x)", "(?ims)"]).to_string(),
            _ => {
                let inner = self.alt(depth + 1);
                match self.below(10) {
                    0..=4 => format!("({})", inner),
                    5..=6 => format!("(?:{})", inner),
                    7 => {
                        self.names += 1;
                        format!("(?P<n{}>{})", self.names, inner)
                    }
                    8 => format!("(?<g{}>{})", self.below(4), inner),
                    _ => format!("({}{})", self.pick(&["?i:", "?m:", "?s:", "?U:", "?-i:", "?x:", "?is:"]), inner),
                }
            }
        }
    }

    fn piece(&mut self, depth: u32) -> String {
        let a = self.atom(depth);
        let q = match self.below(20) {
            0..=2 => "*",
            3..=4 => "+",
            5..=6 => "?",
            7 => "{2}",
            8 => "{0,2}",
            9 => "{1,}",
            10 => "{2,3}",
            11 => "{0}",
            12 => "*?",
            13 => "+?",
            14 => "??",
            15 => "{1,2}?",
            _ => "",
        };
        format!("{}{}", a, q)
    }

    fn concat(&mut self, depth: u32) -> String {
        let n = 1 + self.below(if depth == 0 { 5 } else { 3 });
        (0..n).map(|_| self.piece(depth)).collect()
    }

    fn alt(&mut self, depth: u32) -> String {
        let n = if self.below(3) == 0 { 2 + self.below(2) } else { 1 };
        let mut parts = Vec::new();
        for _ in 0..n {
            parts.push(if self.below(12) == 0 { String::new() } else { self.concat(depth) });
        }
        parts.join("|")
    }

    fn mutate(&mut self, p: &str) -> String {
        let mut b: Vec<char> = p.chars().collect();
        let edits = 1 + self.below(2);
        let junk: Vec<char> = "()[]{}|*+?\\^$.-:,&~<>P=!#x0123456789abc {}".chars().collect();
        for _ in 0..edits {
            let pos = if b.is_empty() { 0 } else { self.below(b.len() as u64 + 1) as usize };
            match self.below(3) {
                0 => b.insert(pos, junk[self.below(junk.len() as u64) as usize]),
                1 if pos < b.len() => {
                    b.remove(pos);
                }
                _ if pos < b.len() => b[pos] = junk[self.below(junk.len() as u64) as usize],
                _ => b.push(junk[self.below(junk.len() as u64) as usize]),
            }
        }
        b.into_iter().collect()
    }

    fn haystack(&mut self) -> Vec<u8> {
        let n = self.below(33) as usize;
        let alphabet: &[u8] = b"aaabbbcccxAB1_ .-\n";
        let mut h = Vec::with_capacity(n);
        for _ in 0..n {
            if self.below(16) == 0 {
                h.push(*[0u8, 0xff, 0x80, 0xc3, 0xa9, b'\t', b'C', b'9'].get(self.below(8) as usize).unwrap());
            } else {
                h.push(alphabet[self.below(alphabet.len() as u64) as usize]);
            }
        }
        h
    }

    // A concatenation around an inner literal (the shapes reverse-inner searches handle):
    // prefix pieces, the literal, suffix pieces; captures and alternations sometimes.
    fn inner_piece(&mut self) -> String {
        let atom = self.pick(&["[a-c]", "[ab]", "\\w", "\\d", "[^@ ]", "[a-c0-9.-]", "x", "[[:alpha:]]", "\\s", ".", "a", "[^-]", "(?i)b"]).to_string();
        let q = self.pick(&["+", "*", "{2}", "{1,3}", "?", "", "+?", "{0,2}"]);
        let p = format!("{}{}", atom, q);
        match self.below(8) {
            0 => format!("({})", p),
            1 => format!("(?:{}|{})", p, self.pick(&["a", "b", "\\d", "c+"])),
            _ => p,
        }
    }

    fn inner_case(&mut self) -> (String, u32, Vec<u8>) {
        let mut p = String::new();
        if self.below(4) == 0 {
            p.push_str(self.pick(&["\\b", "^", "(?m)^", "\\B"]));
        }
        for _ in 0..1 + self.below(3) {
            p.push_str(&self.inner_piece());
        }
        p.push_str(self.pick(&["@", "-", "x", "ab", "\\.", ":", "@@", "-x-", "zz"]));
        for _ in 0..self.below(3) {
            p.push_str(&self.inner_piece());
        }
        if self.below(5) == 0 {
            p.push_str(self.pick(&["$", "\\b", "\\z"]));
        }
        let alphabet: &[u8] = b"aabbc0011@@--x..: \nzzA";
        let n = self.below(48) as usize;
        let hay: Vec<u8> = (0..n).map(|_| alphabet[self.below(alphabet.len() as u64) as usize]).collect();
        (p, 0, hay)
    }

    // Alternations of short strings, case-insensitive ones, mixed ones (the literal-set
    // and case-folding searches).
    fn litset_case(&mut self) -> (String, u32, Vec<u8>) {
        let words = ["ab", "abc", "b", "ba", "Ab", "aB", "xyz", "a", "abcabc", "c-a", "zz", "bc", "abd", "aaaaaaaaab"];
        let n = 1 + self.below(4);
        let mut parts = Vec::new();
        for _ in 0..n {
            let w = words[self.below(words.len() as u64) as usize].to_string();
            parts.push(match self.below(6) {
                0 => format!("(?i:{})", w),
                1 => format!("(?i:{}){}", &w[..1], &w[1..]),
                _ => w,
            });
        }
        let mut p = parts.join("|");
        if self.below(3) == 0 {
            p = format!("(?i){}", p);
        }
        if self.below(5) == 0 {
            p = format!("(?:{}){}", p, self.pick(&["x", "\\b", "[a-c]+", ""]));
        }
        let alphabet: &[u8] = b"aAbBcCxyzZ- ";
        let len = self.below(40) as usize;
        let hay: Vec<u8> = (0..len).map(|_| alphabet[self.below(alphabet.len() as u64) as usize]).collect();
        (p, 0, hay)
    }

    // One class (or byte) repeated: the class-run strategy and its near misses (lazy,
    // swapped greed, zero minimum, flags).
    fn run_case(&mut self) -> (String, u32, Vec<u8>) {
        let atom = self.pick(&["\\w", "\\d", "\\s", "[a-c]", "[^ab]", "a", "x", "[[:alpha:]]", "\\S", ".", "(?s:.)", "(?i)a", "[a-c&&b]", "[ab]", "\\x61", "[^\\n]", "\\W"]);
        let q = self.pick(&["+", "{1,}", "{2,}", "{1,3}", "{2,5}", "{3}", "{2,2}", "+?", "*", "{0,2}", "{1,1}", "{3,}"]);
        let p = format!("{}{}", atom, q);
        let alphabet: &[u8] = b"aaabbbccc012  _\nAB.-x";
        let n = self.below(48) as usize;
        let hay: Vec<u8> = (0..n).map(|_| alphabet[self.below(alphabet.len() as u64) as usize]).collect();
        let flags = if self.below(6) == 0 { [1u32, 4, 8, 9][self.below(4) as usize] } else { 0 };
        (p, flags, hay)
    }

    // Looks, a first byte class, a greedy run, maybe a final boundary: the word-run
    // strategy, and shapes just outside it (rest not exactly \\w, \\B at the end, ...).
    fn word_run_case(&mut self) -> (String, u32, Vec<u8>) {
        let pre = self.pick(&["\\b", "", "(?m)^", "\\B", "\\<", "\\b{start}", "\\b{start-half}", "^", "\\b\\b", "$"]);
        let first = self.pick(&["[A-Za-z_]", "\\w", "[a-c]", "\\d", "a", "[^ ]", "_", "[[:alpha:]]", "\\W"]);
        let rest = self.pick(&["[A-Za-z0-9_]*", "\\w*", "[a-c0-9]*", "\\d*", "", "+", "\\w+", "a*", "[^ ]*", "\\w*?"]);
        let post = self.pick(&["\\b", "", "", "\\b{end}", "\\>", "\\b{end-half}", "\\B", "$", "\\b{start}"]);
        let p = format!("{}{}{}{}", pre, first, rest, post);
        let alphabet: &[u8] = b"aabbcc019__  .-\nABz";
        let n = self.below(48) as usize;
        let hay: Vec<u8> = (0..n).map(|_| alphabet[self.below(alphabet.len() as u64) as usize]).collect();
        (p, if self.below(8) == 0 { 1 } else { 0 }, hay)
    }

    // A look, then digits or an alternation of words of mixed lengths (range-set and Teddy
    // prefilters that skip candidates after a word byte, Teddy buckets with positions past
    // a short literal's end), and shapes just outside (\\B, (?m)^, a first byte that is not
    // a word byte, case folding); haystacks of words, numbers and punctuation, long enough
    // for the vector loops.
    fn led_case(&mut self) -> (String, u32, Vec<u8>) {
        let pre = self.pick(&["\\b", "\\b", "\\<", "\\b{start}", "\\b{start-half}", "\\B", "(?m)^", "", "\\b\\B"]);
        let body = match self.below(4) {
            0 => {
                let n = self.below(4);
                let mut b = String::new();
                for _ in 0..n {
                    b.push_str(self.pick(&["(?:\\d{1,3}\\.)", "\\d{1,3}\\.", "[0-9]+-", "[1-3]x"]));
                }
                b.push_str(self.pick(&["\\d{1,3}", "\\d+", "[0-9a-f]{2,}", "[1-3]", "\\d"]));
                b
            }
            1 | 2 => {
                let words = ["if", "fun", "val", "var", "while", "return", "else", "for", "match", "let", "def", "theorem",
                    "a", "ab", "x_", "_z", "9", "1a", "els", "re"];
                let n = 2 + self.below(11);
                let ws: Vec<&str> = (0..n).map(|_| words[self.below(words.len() as u64) as usize]).collect();
                format!("(?:{})", ws.join("|"))
            }
            _ => self.pick(&["(?:\\.|ab)", "(?:-x|if)", "(?:\\.\\d|12)", "(?: |a)"]).to_string(),
        };
        let post = self.pick(&["\\b", "\\b", "", "\\B", "$", "\\b{end}"]);
        let p = format!("{}{}{}", pre, body, post);
        let tokens = ["if", "fun", "val", "while", "let", "x", "_", "9", "12", "3.4", "255.", "a1", "1a", " ", ".", "-",
            "\n", "theorem", "ret", "return", "els", "else", "IF", "Val", "1.2.3.4", "abc"];
        let want = self.below(120) as usize;
        let mut hay = Vec::new();
        while hay.len() < want {
            hay.extend_from_slice(unescape(tokens[self.below(tokens.len() as u64) as usize]).as_slice());
        }
        (p, if self.below(6) == 0 { 1 } else { 0 }, hay)
    }

    fn case(&mut self) -> (String, u32, Vec<u8>) {
        self.names = 0;
        if self.below(6) == 0 {
            return self.led_case();
        }
        if self.below(4) == 0 {
            return self.inner_case();
        }
        if self.below(5) == 0 {
            return self.word_run_case();
        }
        if self.below(5) == 0 {
            return self.run_case();
        }
        if self.below(6) == 0 {
            return self.litset_case();
        }
        let mut p = self.alt(0);
        if self.below(7) == 0 {
            p = self.mutate(&p);
        }
        let flags = if self.below(8) == 0 { (self.below(32)) as u32 } else { 0 };
        let hay = self.haystack();
        (p, flags, hay)
    }
}

// ---------------------------------------------------------------- Unicode cases

// Characters for Unicode haystacks and literals: ASCII, Latin-1 and Latin Extended (case
// pairs, ß ẞ, the dotted and dotless i), the case-folding specials (K KELVIN SIGN, ſ LONG S,
// σ ς Σ, ǅ titlecase), Greek, Cyrillic, Hebrew, Arabic, Devanagari (and their digits),
// CJK, kana, Hangul, emoji, combining marks, Unicode spaces, and characters at the UTF-8
// length boundaries.
const UCHARS: &[&str] = &[
    "a", "b", "c", "k", "K", "s", "S", "x", "A", "B", "e", "z", "_", "0", "1", "9", " ", ".", "-", ",", "\n", "\t",
    "é", "É", "à", "ñ", "Ñ", "ü", "ß", "ẞ", "ı", "İ", "ø", "æ", "Æ", "ǅ", "ǆ", "Ǆ", "ﬀ",
    "\u{212A}", "ſ", "σ", "ς", "Σ", "α", "β", "γ", "Δ", "δ", "ω", "Ω", "ά", "ΐ",
    "к", "К", "а", "я", "Я", "ё", "Ё", "ж", "Щ",
    "א", "ש", "ع", "ب", "١", "٣", "क", "ष", "५", "०",
    "中", "文", "字", "人", "あ", "ア", "ン", "한", "글",
    "😀", "🦀", "👍", "\u{1F3FD}", "\u{0300}", "\u{0301}", "\u{200D}", "\u{FE0F}",
    "\u{00A0}", "\u{2003}", "\u{3000}", "\u{2028}", "\u{85}",
    "\u{7F}", "\u{80}", "\u{7FF}", "\u{800}", "\u{FFFF}", "\u{10000}", "\u{10FFFF}", "\u{D7FF}", "\u{E000}",
];

// Byte sequences that are not UTF-8 (for the modes that take any haystack).
const BADBYTES: &[&[u8]] = &[
    b"\xff", b"\x80", b"\xc3", b"\xe2\x82", b"\xed\xa0\x80", b"\xf4\x90\x80\x80", b"\xc0\xaf", b"\xa9",
    b"\xf0\x9f\x98", b"\xe0\x80\x80", b"\xfe",
];

impl Gen {
    fn uchar(&mut self) -> &'static str {
        UCHARS[self.below(UCHARS.len() as u64) as usize]
    }

    fn uhay(&mut self, bad: bool) -> Vec<u8> {
        let n = self.below(28) as usize;
        let mut h = Vec::new();
        for _ in 0..n {
            if bad && self.below(10) == 0 {
                h.extend_from_slice(BADBYTES[self.below(BADBYTES.len() as u64) as usize]);
            } else {
                h.extend_from_slice(self.uchar().as_bytes());
            }
        }
        h
    }

    fn ulit(&mut self) -> String {
        let c = self.uchar();
        match c {
            "\n" => "\\n".to_string(),
            "\t" => "\\t".to_string(),
            " " if self.below(2) == 0 => "\\x20".to_string(),
            "." | "-" => format!("\\{}", c),
            _ => {
                let ch = c.chars().next().unwrap() as u32;
                match self.below(8) {
                    0 => format!("\\x{{{:x}}}", ch),
                    1 if ch < 0x10000 => format!("\\u{:04x}", ch),
                    2 if ch <= 0xFF => format!("\\x{:02x}", ch),
                    _ => c.to_string(),
                }
            }
        }
    }

    fn uprop(&mut self) -> String {
        let names = [
            "L", "Lu", "Ll", "Lt", "Lm", "Lo", "N", "Nd", "Nl", "No", "P", "Pd", "Ps", "S", "Sm", "Z", "Zs", "M", "Mn",
            "C", "Cc", "Cf", "Cn", "Greek", "Cyrillic", "Han", "Latin", "Arabic", "Devanagari", "Hebrew",
            "Hiragana", "Katakana", "Hangul", "Common", "Inherited", "Letter", "Decimal_Number", "Alphabetic",
            "White_Space", "Uppercase", "Lowercase", "Emoji", "Emoji_Presentation", "Any", "Assigned", "ASCII",
            "sc=Greek", "scx=Grek", "scx:Hira", "gc=Lu", "gc:Nd", "General_Category=Letter", "Script=Latin",
            "age=3.0", "Age:V6_1", "wb=ALetter", "gcb=Extend", "sb=Upper", "greek", "IsGreek", "is_greek", " Greek ",
            "Greek_", "Lu!=x", "sc!=Latin", "lc", "cf", "sc", "Foo", "^Greek", "", ":", "isc", "Nd=", "gc=",
            "ideographic", "XID_Start", "Dash", "Hex_Digit", "ahex", "Math", "Changes_When_Casefolded",
        ];
        let n = names[self.below(names.len() as u64) as usize];
        let one = ["L", "N", "P", "S", "Z", "M", "C", "l", "n", "Q", "é"];
        match self.below(10) {
            0 => format!("\\p{}", one[self.below(one.len() as u64) as usize]),
            1 => format!("\\P{}", one[self.below(one.len() as u64) as usize]),
            2 | 3 => format!("\\P{{{}}}", n),
            _ => format!("\\p{{{}}}", n),
        }
    }

    fn uclass(&mut self, depth: u32) -> String {
        let mut s = String::from("[");
        if self.below(3) == 0 {
            s.push('^');
        }
        let n = 1 + self.below(3);
        for _ in 0..n {
            match self.below(14) {
                0..=3 => s.push_str(&self.ulit()),
                4..=5 => s.push_str(self.pick(&["a-z", "α-ω", "А-Я", "а-яё", "\\x{100}-\\x{17f}", "😀-🙏", "0-9", "Ā-ž",
                    "\\x00-\\x7f", "\\x80-\\xff", "ぁ-ゖ", "一-龥", "\\u0370-\\u03ff", "k-s", "K-S", "σ-ω"])),
                6..=7 => s.push_str(self.pick(&["\\d", "\\w", "\\s", "\\D", "\\W", "\\S"])),
                8..=9 => { let p = self.uprop(); s.push_str(&p) }
                10 => s.push_str(self.pick(&["[:alpha:]", "[:digit:]", "[:^alpha:]", "[:space:]", "[:word:]", "[:upper:]"])),
                11 if depth < 2 => { let c = self.uclass(depth + 1); s.push_str(&c) }
                12 if depth < 2 => {
                    s.push_str(self.pick(&["&&", "--", "~~"]));
                    let r = match self.below(3) { 0 => self.uprop(), 1 => self.uclass(depth + 1), _ => self.ulit() };
                    s.push_str(&r);
                }
                _ => s.push_str(&self.ulit()),
            }
        }
        s.push(']');
        s
    }

    fn uatom(&mut self, depth: u32) -> String {
        let r = self.below(if depth >= 3 { 72 } else { 100 });
        match r {
            0..=24 => self.ulit(),
            25..=28 => ".".to_string(),
            29..=36 => self.pick(&["\\w", "\\d", "\\s", "\\W", "\\D", "\\S", "\\w", "\\d"]).to_string(),
            37..=42 => self.uprop(),
            43..=52 => self.uclass(0),
            53..=60 => self.pick(&["\\b", "\\B", "^", "$", "\\A", "\\z", "\\<", "\\>", "\\b{start}", "\\b{end}",
                "\\b{start-half}", "\\b{end-half}", "(?m)^", "(?m)$", "\\b", "\\B"]).to_string(),
            61..=63 => self.pick(&["(?i)", "(?-u)", "(?u)", "(?i-u)", "(?-i)", "(?s)", "(?is)", "(?x)", "(?iu)", "(?m)"]).to_string(),
            64..=67 => {
                // a scope with Unicode off: bytes classes and boundaries (some match invalid
                // UTF-8: errors in UTF-8 mode)
                let inner = self.pick(&["\\w", "\\b", "[a-z]", "\\d+", ".", "\\xff", "[^a]", "\\W", "\\B", "(?i:k)", "\\s",
                    "[[:^alpha:]]", "\\x41", "[\\x00-\\x7f]", "é", "[é]", "\\p{L}", "\\x{e9}"]);
                format!("(?-u:{})", inner)
            }
            _ => {
                let inner = self.ualt(depth + 1);
                match self.below(10) {
                    0..=4 => format!("({})", inner),
                    5..=6 => format!("(?:{})", inner),
                    7 => {
                        self.names += 1;
                        let nm = self.pick(&["n", "名", "σ", "x_", "é", "ab", "Ω1"]);
                        format!("(?P<{}{}>{})", nm, self.names, inner)
                    }
                    8 => format!("(?u:{})", inner),
                    _ => format!("({}{})", self.pick(&["?i:", "?-u:", "?u:", "?s:", "?iu:", "?i-u:", "?U:"]), inner),
                }
            }
        }
    }

    fn upiece(&mut self, depth: u32) -> String {
        let a = self.uatom(depth);
        let q = match self.below(20) {
            0..=2 => "*",
            3..=5 => "+",
            6..=7 => "?",
            8 => "{2}",
            9 => "{0,2}",
            10 => "{1,}",
            11 => "{2,3}",
            12 => "*?",
            13 => "+?",
            14 => "??",
            _ => "",
        };
        format!("{}{}", a, q)
    }

    fn uconcat(&mut self, depth: u32) -> String {
        let n = 1 + self.below(if depth == 0 { 4 } else { 3 });
        (0..n).map(|_| self.upiece(depth)).collect()
    }

    fn ualt(&mut self, depth: u32) -> String {
        let n = if self.below(4) == 0 { 2 + self.below(2) } else { 1 };
        let mut parts = Vec::new();
        for _ in 0..n {
            parts.push(if self.below(14) == 0 { String::new() } else { self.uconcat(depth) });
        }
        parts.join("|")
    }

    // A Unicode case: a mode (UTF-8 mode most often), a pattern, a haystack (invalid UTF-8
    // sometimes, where the mode allows it, and for UTF-8 mode through the meta regex).
    fn ucase(&mut self) -> (String, u32, Vec<u8>) {
        self.names = 0;
        let mode = match self.below(10) { 0..=5 => 96, 6..=8 => 32, _ => 0 };
        let bad = self.below(5) == 0;
        let p = match self.below(8) {
            0 => {
                // runs of classes and words (\w+, \b\w+\b, \p{L}+, \d{2,})
                let pre = self.pick(&["", "", "\\b", "(?m)^", "\\B", "\\<", "\\b{start}"]);
                let a = self.pick(&["\\w", "\\d", "\\s", "\\p{L}", "\\p{Greek}", "\\p{Cyrillic}", "\\p{Han}", "[^\\s]", ".",
                    "\\W", "[α-ω]", "\\p{Lu}", "(?i)σ", "(?i)k", "(?i)s", "[\\w--\\d]", "\\pN"]);
                let q = self.pick(&["+", "{2,}", "{1,3}", "*", "+?", "{2}"]);
                let post = self.pick(&["", "", "\\b", "$", "\\B", "\\>", "\\b{end}"]);
                format!("{}{}{}{}", pre, a, q, post)
            }
            1 => {
                // case-insensitive words in several scripts
                let w = self.pick(&["sherlock", "Holmes", "straße", "STRASSE", "σίσυφος", "ΣΊΣΥΦΟΣ", "kelvin", "Шерлок",
                    "холмс", "café", "ǅungla", "ſtar", "Kα", "δΔ"]);
                let alt = if self.below(3) == 0 { format!("|{}", self.pick(&["watson", "Ватсон", "ωμέγα", "k"])) } else { String::new() };
                format!("(?i){}{}", w, alt)
            }
            2 => self.uprop(),
            3 => self.uclass(0),
            _ => self.ualt(0),
        };
        let p = if self.below(10) == 0 { self.mutate(&p) } else { p };
        let flags = mode | if self.below(8) == 0 { [1u32, 2, 4, 8, 16, 5][self.below(6) as usize] } else { 0 };
        let strbad = self.below(6) == 0;
        let hay = self.uhay(bad && mode != 96 || (mode == 96 && strbad));
        (p, flags, hay)
    }
}

fn unescape(s: &str) -> Vec<u8> {
    let b = s.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    while i < b.len() {
        if b[i] == b'\\' && i + 1 < b.len() {
            match b[i + 1] {
                b'n' => { out.push(b'\n'); i += 2; }
                b't' => { out.push(b'\t'); i += 2; }
                b'r' => { out.push(b'\r'); i += 2; }
                b'\\' => { out.push(b'\\'); i += 2; }
                b'x' if i + 3 < b.len() => {
                    out.push(u8::from_str_radix(&s[i + 2..i + 4], 16).expect("hex escape"));
                    i += 4;
                }
                _ => { out.push(b[i]); i += 1; }
            }
        } else {
            out.push(b[i]);
            i += 1;
        }
    }
    out
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let stdout = std::io::stdout();
    let mut out = std::io::BufWriter::new(stdout.lock());
    match args.get(1).map(|s| s.as_str()) {
        Some("gen") => {
            let seed: u64 = args[2].parse().expect("seed");
            let n: u64 = args[3].parse().expect("count");
            let mut g = Gen { s: seed.wrapping_mul(0x2545F4914F6CDD1D) ^ 0x1234567, names: 0 };
            for _ in 0..n {
                let (p, f, h) = g.case();
                writeln!(out, "{}", line(&p, f, &h)).unwrap();
            }
        }
        Some("ugen") => {
            let seed: u64 = args[2].parse().expect("seed");
            let n: u64 = args[3].parse().expect("count");
            let mut g = Gen { s: seed.wrapping_mul(0x9E3779B97F4A7C15) ^ 0x7777, names: 0 };
            for _ in 0..n {
                let (p, f, h) = g.ucase();
                writeln!(out, "{}", line(&p, f, &h)).unwrap();
            }
        }
        Some("uclass") => {
            // per pattern: hex(pattern) \t ranges (lo-hi,... in hex) as regex-syntax gives the
            // class (Unicode and UTF-8 mode), or ERR; the C checker matches every scalar value
            let f = std::fs::File::open(&args[2]).expect("pattern file");
            for l in std::io::BufReader::new(f).lines() {
                let l = l.unwrap();
                if l.is_empty() || l.starts_with('#') {
                    continue;
                }
                let hir = regex_syntax::ParserBuilder::new().utf8(true).unicode(true).build().parse(&l);
                let ranges: Option<Vec<(u32, u32)>> = match hir {
                    Err(_) => None,
                    Ok(h) => match h.kind() {
                        regex_syntax::hir::HirKind::Class(regex_syntax::hir::Class::Unicode(c)) => {
                            Some(c.ranges().iter().map(|r| (r.start() as u32, r.end() as u32)).collect())
                        }
                        regex_syntax::hir::HirKind::Class(regex_syntax::hir::Class::Bytes(c)) => {
                            Some(c.ranges().iter().map(|r| (r.start() as u32, r.end() as u32)).collect())
                        }
                        regex_syntax::hir::HirKind::Literal(lit) => {
                            let s = std::str::from_utf8(&lit.0).expect("utf8 literal");
                            let c = s.chars().next().unwrap() as u32;
                            assert_eq!(s.chars().count(), 1);
                            Some(vec![(c, c)])
                        }
                        k => panic!("not a class: {} {:?}", l, k),
                    },
                };
                match ranges {
                    None => writeln!(out, "{}\tERR", hex(l.as_bytes())).unwrap(),
                    Some(rs) => {
                        let v: Vec<String> = rs.iter().map(|(a, b)| format!("{:x}-{:x}", a, b)).collect();
                        writeln!(out, "{}\t{}", hex(l.as_bytes()), if v.is_empty() { "-".to_string() } else { v.join(",") }).unwrap();
                    }
                }
            }
        }
        Some("expect") => {
            let f = std::fs::File::open(&args[2]).expect("case file");
            for l in std::io::BufReader::new(f).lines() {
                let l = l.unwrap();
                if l.is_empty() || l.starts_with('#') {
                    continue;
                }
                let mut it = l.split('\t');
                let pat = it.next().unwrap();
                let hay = unescape(it.next().unwrap_or(""));
                let flags: u32 = it.next().map(|x| x.parse().expect("flags")).unwrap_or(0);
                writeln!(out, "{}", line(pat, flags, &hay)).unwrap();
            }
        }
        _ => {
            eprintln!("usage: oracle gen SEED N | ugen SEED N | expect FILE | uclass FILE");
            std::process::exit(2);
        }
    }
}
