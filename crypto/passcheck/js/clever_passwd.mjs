// clever-passwd for JavaScript: zxcvbn's result object (zxcvbn 4.4.2) from the Clever core
// (out/dist/clever_passwd.wasm or out/dist/clever_passwd.direct.wasm) and its dictionary
// (data/clever_passwd_dict.bin), plus EFF passphrases from crypto.getRandomValues.
//
//   const zx = await createPasswd({ wasm, lists });  // wasm: bytes or a WebAssembly.Module; lists:
//                                                    // data/clever_passwd_lists.txt (or dict:
//                                                    // data/clever_passwd_dict.bin, prebuilt)
//   zx.estimate("Tr0ub4dour&3")                      // { score, guesses, guesses_log10,
//                                                    //   crack_times_seconds, crack_times_display,
//                                                    //   feedback, sequence, ... } as zxcvbn's
//   zx.passphrase({ words: 5, list: "large", sep: "-", caps: false, digit: false })
//
// The strings (feedback, crack time display) are zxcvbn's English ones; the core returns codes.

const WARNINGS = [
  "",
  "This is a top-10 common password",
  "This is a top-100 common password",
  "This is a very common password",
  "This is similar to a commonly used password",
  "A word by itself is easy to guess",
  "Names and surnames by themselves are easy to guess",
  "Common names and surnames are easy to guess",
  "Straight rows of keys are easy to guess",
  "Short keyboard patterns are easy to guess",
  'Repeats like "aaa" are easy to guess',
  'Repeats like "abcabcabc" are only slightly harder to guess than "abc"',
  "Sequences like abc or 6543 are easy to guess",
  "Recent years are easy to guess",
  "Dates are often easy to guess",
];
const SUGGESTIONS = [
  "",
  "Use a few words, avoid common phrases",
  "No need for symbols, digits, or uppercase letters",
  "Add another word or two. Uncommon words are better.",
  "Capitalization doesn't help very much",
  "All-uppercase is almost as easy to guess as all-lowercase",
  "Reversed words aren't much harder to guess",
  "Predictable substitutions like '@' instead of 'a' don't help very much",
  "Use a longer keyboard pattern with more turns",
  "Avoid repeated words and characters",
  "Avoid sequences",
  "Avoid recent years",
  "Avoid years that are associated with you",
  "Avoid dates and years that are associated with you",
];
const UNITS = ["less than a second", "second", "minute", "hour", "day", "month", "year", "centuries"];
const SCENARIOS = ["online_throttling_100_per_hour", "online_no_throttling_10_per_second",
  "offline_slow_hashing_1e4_per_second", "offline_fast_hashing_1e10_per_second"];
const PATTERNS = ["bruteforce", "dictionary", "spatial", "repeat", "sequence", "regex", "date"];
const DICTS = [null, "passwords", "english_wikipedia", "female_names", "surnames", "us_tv_and_film", "male_names", "user_inputs"];
const GRAPHS = ["qwerty", "dvorak", "keypad", "mac_keypad"];
const SEQ_NAMES = ["lower", "upper", "digits", "unicode"];
const MAXN = 256;
const L33T_CH = "4@8({[<3691!|70$5+%2"; // src/guess.clvr L33T_CH, LETTER
const LETTERS = " abcegilostxz";
const log10 = (n) => Math.log(n) / Math.log(10); // zxcvbn's own

export async function createPasswd({ wasm, dict, lists, refYear = new Date().getFullYear() }) {
  const mod = wasm instanceof WebAssembly.Module ? wasm : await WebAssembly.compile(wasm);
  const imports = {};
  for (const imp of WebAssembly.Module.imports(mod)) {
    imports[imp.module] ??= {};
    imports[imp.module][imp.name] = () => { throw new Error(`clever-passwd: unexpected import ${imp.name}`); };
  }
  const ex = (await WebAssembly.instantiate(mod, imports)).exports;
  const wsSize = Number(ex.clever_passwd_ws_size()), outSize = Number(ex.clever_passwd_out_size());
  const al = (x) => Math.ceil(x / 16) * 16;
  const base = al(Number(ex.__heap_base.value));
  const grow = (end) => { const need = Math.ceil(end / 65536) - ex.memory.buffer.byteLength / 65536; if (need > 0) ex.memory.grow(need); };
  // the dictionary: given (data/clever_passwd_dict.bin), or built here from the lists' text
  // (data/clever_passwd_lists.txt, the smaller download), its workspace reused afterwards
  const pDict = base;
  let dictSize;
  if (dict) {
    const d = dict instanceof Uint8Array ? dict : new Uint8Array(dict);
    grow(pDict + d.length);
    new Uint8Array(ex.memory.buffer, pDict, d.length).set(d);
    dictSize = d.length;
  } else {
    const t = typeof lists === "string" ? new TextEncoder().encode(lists) : lists instanceof Uint8Array ? lists : new Uint8Array(lists);
    const n = BigInt(t.length), bound = Number(ex.clever_passwd_dict_build_bound(n)), bws = Number(ex.clever_passwd_dict_build_ws_size(n));
    const pBws = al(pDict + bound), pText = al(pBws + bws);
    grow(pText + t.length);
    new Uint8Array(ex.memory.buffer, pText, t.length).set(t);
    const r = BigInt.asUintN(64, ex.clever_passwd_dict_build(pDict, BigInt(bound), pText, n, pBws, BigInt(bws)));
    if (r >= 1n << 63n) throw new Error(`clever-passwd: the word lists are malformed (error ${r & 0xffn})`);
    dictSize = Number(r);
  }
  // memory: heap base | dict | ws | out | pw (2 * 257) | lower | user (16 KiB) | passphrase out | random
  const pWs = al(pDict + dictSize), pOut = al(pWs + wsSize);
  const pPw = al(pOut + outSize), pLo = pPw + 1024, pUser = pLo + 1024, pPp = pUser + 16384, pRnd = pPp + 1024, end = pRnd + 1024;
  grow(end);
  if (!ex.clever_passwd_dict_ok(pDict, BigInt(dictSize))) throw new Error("clever-passwd: not a clever-passwd dictionary");
  const dictBytes = { length: dictSize };
  const dictLen = BigInt(dictBytes.length), wsLen = BigInt(wsSize), outLen = BigInt(outSize);

  // the core's result for password (first 257 units: 256 analysed, one more to flag truncation)
  function raw(password, userInputs) {
    const mem = ex.memory.buffer;
    const pw = password.length > MAXN + 1 ? password.slice(0, MAXN + 1) : password;
    const u16 = new Uint16Array(mem, pPw, pw.length), l16 = new Uint16Array(mem, pLo, pw.length);
    for (let i = 0; i < pw.length; i++) u16[i] = pw.charCodeAt(i);
    // each unit's lower case: toLowerCase() when it keeps the length (all but U+0130), else
    // code point by code point with U+0130 standing for itself (the core expands it)
    let lower = pw.toLowerCase();
    if (lower.length !== pw.length) {
      lower = "";
      for (const cp of pw) { const l = cp.toLowerCase(); lower += l.length === cp.length ? l : cp; }
    }
    for (let i = 0; i < pw.length; i++) l16[i] = lower.charCodeAt(i);
    const loLen = pw.length * 2;
    let ul = 0;
    if (userInputs && userInputs.length) {
      const dv = new DataView(mem, pUser, 16384);
      for (const arg of userInputs) {
        if (!["string", "number", "boolean"].includes(typeof arg)) continue;
        const s = arg.toString().toLowerCase();
        if (ul + 2 + 2 * s.length > 16384) break;
        dv.setUint16(ul, s.length, true); ul += 2;
        for (let i = 0; i < s.length; i++, ul += 2) dv.setUint16(ul, s.charCodeAt(i), true);
      }
    }
    const r = Number(ex.clever_passwd_estimate(pOut, outLen, pPw, BigInt(pw.length * 2), pLo, BigInt(loLen),
      pUser, BigInt(ul), pDict, dictLen, refYear, pWs, wsLen));
    if (r !== 0) throw new Error(`clever-passwd: error ${r}`);
    return new DataView(ex.memory.buffer, pOut, outSize);
  }

  function estimate(password, userInputs = []) {
    const t0 = Date.now();
    password = String(password);
    const o = raw(password, userInputs);
    const n = o.getUint32(4, true);
    const pw = password.slice(0, n);
    const guesses = o.getFloat64(8, true);
    const crack_times_seconds = {}, crack_times_display = {};
    SCENARIOS.forEach((s, k) => {
      crack_times_seconds[s] = o.getFloat64(24 + 8 * k, true);
      const unit = o.getUint8(56 + k), num = o.getUint16(72 + 2 * k, true);
      crack_times_display[s] = unit === 0 || unit === 7 ? UNITS[unit] : `${num} ${UNITS[unit]}${num !== 1 ? "s" : ""}`;
    });
    const nsug = o.getUint8(62);
    const suggestions = [];
    for (let k = 0; k < nsug; k++) suggestions.push(SUGGESTIONS[o.getUint8(64 + k)]);
    const sequence = [];
    const ns = o.getUint32(80, true);
    for (let x = 0; x < ns; x++) {
      const at = 128 + 64 * x, kind = o.getUint8(at), i = o.getUint16(at + 4, true), j = o.getUint16(at + 6, true);
      const g = o.getFloat64(at + 8, true);
      const m = { pattern: PATTERNS[kind], i, j, token: pw.slice(i, j + 1), guesses: g, guesses_log10: log10(g) };
      const a = o.getUint32(at + 16, true), b = o.getUint32(at + 20, true), sub = o.getUint8(at + 1), fl = o.getUint8(at + 2);
      if (kind === 1) {
        m.rank = a; m.dictionary_name = DICTS[sub]; m.reversed = (fl & 1) !== 0; m.l33t = (fl & 2) !== 0;
        m.base_guesses = a; m.uppercase_variations = o.getFloat64(at + 24, true); m.l33t_variations = o.getFloat64(at + 32, true);
        // zxcvbn's matched_word: the lower-cased (substituted, reversed) password at the match
        if (m.reversed) {
          m.matched_word = [...pw].reverse().join("").toLowerCase().slice(n - 1 - j, n - i);
        } else if (m.l33t) {
          // the whole table (20 nibbles); zxcvbn's sub: the pairs whose char is in the token
          const table = {};
          for (let k = 0; k < 20; k++) {
            const l = (o.getUint8(at + 40 + (k >> 1)) >> (4 * (k & 1))) & 15;
            if (l) table[L33T_CH[k]] = LETTERS[l];
          }
          m.sub = {};
          for (const [c, l] of Object.entries(table)) if (m.token.includes(c)) m.sub[c] = l;
          m.matched_word = pw.split("").map((c) => table[c] || c).join("").toLowerCase().slice(i, j + 1);
          m.sub_display = Object.entries(m.sub).map(([k, v]) => `${k} -> ${v}`).join(", ");
        } else {
          m.matched_word = pw.toLowerCase().slice(i, j + 1);
        }
      } else if (kind === 2) {
        m.graph = GRAPHS[sub]; m.turns = a; m.shifted_count = b;
      } else if (kind === 3) {
        m.base_token = m.token.slice(0, a); m.repeat_count = b; m.base_guesses = o.getFloat64(at + 24, true);
        m.base_matches = []; // not reported by the core
      } else if (kind === 4) {
        m.sequence_name = SEQ_NAMES[sub]; m.sequence_space = a; m.ascending = (fl & 4) !== 0;
      } else if (kind === 5) {
        m.regex_name = "recent_year";
      } else if (kind === 6) {
        const sepc = Number(o.getBigUint64(at + 24, true));
        m.separator = sub ? String.fromCharCode(sepc) : ""; m.year = a; m.day = b & 255; m.month = b >> 8;
      }
      sequence.push(m);
    }
    return {
      password, guesses, guesses_log10: log10(guesses), sequence, calc_time: Date.now() - t0,
      crack_times_seconds, crack_times_display, score: o.getUint8(60),
      feedback: { warning: WARNINGS[o.getUint8(61)], suggestions },
    };
  }

  // A passphrase of `words` words from the EFF large (7,776) or short (1,296) list
  function passphrase({ words = 5, list = "large", sep = "-", caps = false, digit = false } = {}, random = (n) => crypto.getRandomValues(new Uint8Array(n))) {
    const flags = (caps ? 1 : 0) | (digit ? 2 : 0);
    const sepCode = sep === "" ? 256 : sep.charCodeAt(0);
    if (sep.length > 1 || (sep !== "" && sepCode > 255)) throw new Error("clever-passwd: the separator is one byte or none");
    for (let tries = 0; tries < 8; tries++) {
      const rnd = random(Math.min(1024, words * 4 + 32));
      new Uint8Array(ex.memory.buffer, pRnd, rnd.length).set(rnd);
      const r = BigInt.asUintN(64, ex.clever_passwd_passphrase(pPp, 1024n, pRnd, BigInt(rnd.length), words, list === "short" ? 1 : 0, sepCode, flags));
      if (r < (1n << 63n)) return new TextDecoder().decode(new Uint8Array(ex.memory.buffer, pPp, Number(r)));
      if ((r & 0xffn) !== 6n) throw new Error(`clever-passwd: error ${r & 0xffn}`);
    }
    throw new Error("clever-passwd: the random source keeps failing");
  }

  return { estimate, passphrase, raw, exports: ex };
}
