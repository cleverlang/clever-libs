# clever-kdf test vectors

Expected values for HMAC, HKDF, PBKDF2 and SCRAM with SHA-256.
Every expected value comes from a published RFC or from independent implementations that agree byte for byte (the five SCRAM
intermediates are the exception, see "Provenance"). No value was taken from the library under test.

## Files

| File | Records | RFC | python+openssl | Holds |
|---|---|---|---|---|
| `hmac_sha256.tv` | 29 | 7 (RFC 4231 test cases 1 to 7) | 22 | HMAC-SHA-256 |
| `hkdf_sha256.tv` | 16 | 3 (RFC 5869 A.1 to A.3) | 13 | HKDF-SHA-256, with `prk` and `okm` |
| `pbkdf2_sha256.tv` | 19 | 2 (RFC 7914 section 11) | 17 | PBKDF2-HMAC-SHA-256 |
| `scram_sha256.tv` | 1 | 1 (RFC 7677 section 3) | 0 | the SCRAM-SHA-256 example exchange plus derived intermediates |
| `rfc/rfc4231.txt`, `rfc/rfc5869.txt`, `rfc/rfc7914.txt`, `rfc/rfc7677.txt` | | | | verbatim excerpts, two `#` header lines (URL, sections) then the RFC text unchanged (page breaks included) |

65 records in total (29 + 16 + 19 + 1): 13 from RFCs (7 + 3 + 2 + 1) and 52 python+openssl edge-case records (22 + 13 + 17).
RFC 5869 appendix A.4 to A.7 (SHA-1) is present in the excerpt but not in any `.tv`.

## Record format

`#` comment lines; records separated by a blank line; each record is `key = value` lines. Split each line at the FIRST `=` and
strip spaces. Binary values are lower-case hex without separators; an empty input is written `key =` with nothing after the sign.
Integers are decimal. Every record has `name` (unique in its file) and `source`.
- HMAC: `key`, `msg`, `out`, and `out_len` (bytes) only when the RFC truncates (RFC 4231 test case 5: `out_len = 16`, `out` is the 16 bytes).
- HKDF: `ikm`, `salt`, `info`, `len` (bytes), `prk`, `okm`.
- PBKDF2: `password`, `salt`, `iterations`, `len` (bytes), `out`. The RFC 7914 strings are passed as ASCII bytes (hex here).
- SCRAM: text fields are literal ASCII (not hex): `user`, `password`, `client_nonce`, `server_nonce` (the full combined nonce),
  `salt_b64`, `iterations`, `client_first_bare`, `server_first`, `client_final_without_proof`, `auth_message`,
  `client_proof_b64`, `server_signature_b64`. Hex fields: `salt`, `client_proof`, `server_signature`, `salted_password`,
  `client_key`, `stored_key`, `client_signature`, `server_key`. `derived_source` marks the five intermediates.

## Provenance

- `source = RFC ... section ...`: transcribed from the RFC excerpt in `rfc/` by a script that reads the excerpt, and
  asserts the octet counts the RFC prints in brackets, for example "(22 octets)". The RFC display wraps in RFC 7677 section 3 are
  joined with no space (the RFC breaks lines after commas that are followed by no space on the wire); the SCRAM check below
  proves this reading, because the RFC's proof and signature are reproduced from the joined text.
- SCRAM record: user, password, nonces, salt, iteration count, messages, `client_proof` and `server_signature` (base64 and hex) are the
  RFC 7677 section 3 values. `salted_password`, `client_key`, `stored_key`, `client_signature` and `server_key` are not printed in the
  RFC: the record marks them `derived_source = derived (python), consistent with RFC 7677 section 3`, and cross-check 3 shows that
  they reproduce the RFC's proof and signature.
- `source = python+openssl`: computed by two tools that had to agree on every case; a case on which they disagreed would have been
  withheld (there were none; the one omission, HKDF length 0, was a refusal, not a disagreement, see below).
  - Python 3.9.6 (backed by LibreSSL 2.8.3): `hmac`, `hashlib.pbkdf2_hmac`, and HKDF written directly from RFC 5869
    on top of `hmac`; run as `python3 -I`.
  - OpenSSL 4.1.0 command line (a different code base from the Python backend): `openssl mac ... HMAC`,
    `openssl kdf ... HKDF` (modes EXTRACT_ONLY for `prk`, EXTRACT_AND_EXPAND for `okm`) and `openssl kdf ... PBKDF2`, all with hex
    arguments. An `openssl` that is LibreSSL has no `kdf` subcommand; use an OpenSSL 3 or newer.
- Input byte patterns (n bytes, i from 0): `key[i] = i mod 251`, `msg[i] = (7*i + 3) mod 256`, HKDF `ikm[i] = (5*i + 1) mod 256`,
  `salt[i] = (3*i + 2) mod 256`, `info[i] = (9*i + 4) mod 256`, PBKDF2 `password100[i] = 0x21 + (i mod 94)`,
  `password210bin[i] = (11*i + 5) mod 256`, `salt64bin[i] = (13*i + 1) mod 256`. Lengths are in the record names. The actual bytes are in
  the records, so a test can use either. Pattern generation was re-verified with an independent generator (awk) for all
  pattern-derived fields in the files (see "Reproduce").
- Edge-case lists: HMAC key lengths 0, 1, 20, 32, B-1, B, B+1, 2B, 2B+1 (B = 64) with msg(37); message lengths 0, 1, 55, 56, 57, 63, 64, 65,
  119, 120, 128 with key(20); also empty key with msg(64) and key(32) with empty message.
  HKDF lengths 1, 31, 32, 33, 64, 255, 8160 plus empty salt, empty info, both empty, empty IKM, a 100-byte salt and a 32-zero-byte salt (all
  other inputs ikm(32), salt(32), info(20)). PBKDF2 iterations 1, 2, 4096, 100000 (and 600000 once) with password/salt =
  ASCII "password"/"salt"; output lengths 1, 20, 32, 33, 64, 65 at iteration 2; empty salt, empty password, both empty; a 100-byte
  password; a 210-byte binary password containing 0x00; a 64-byte binary salt containing 0x00; and a
  257-block output (8200 bytes) at iteration 1 to exercise block indices above 255.
- HKDF output length 0 is not recorded: Python (RFC formula, N = 0) yields an empty output, but the OpenSSL CLI refuses `-keylen 0`
  ("Non-positive number"), so there is no second tool. The smallest recorded length is 1. Error cases (HKDF L > 255*hLen, PBKDF2
  dkLen > (2^32-1)*hLen, iteration count 0) have no vector because the format has no field for them; `tests/refusals/` checks them.

## Cross-checks done

1. Every `.tv` record, RFC-sourced and edge, was recomputed from its inputs by three programs: Python `hmac`/`hashlib`, the OpenSSL 4.1.0
   CLI, and a third implementation written by hand from RFC 2104 / RFC 5869 / RFC 8018 on top of bare `hashlib` digests. All three agree with every
   recorded value (script below; 0 mismatches). Because the RFC values were recomputed from the RFC's inputs, this also catches any transcription
   error in an RFC input or output. The script was shown to fail when a vector hex digit is altered.
2. Each RFC vector was read twice against the RFC text: first by the extraction script from the verbatim excerpt (with the RFC's printed
   octet counts asserted), then in the reverse direction: every recorded RFC value was searched for in the excerpt text
   after removing whitespace, `0x` and parenthesised annotations.
3. SCRAM: the computed `client_proof` (base64 `dHzbZapWIk4jUhN+Ute9ytag9zjfMHgsqmmiz7AndVQ=`) and `server_signature`
   (base64 `6rriTRBi23WpRR/wtup+mMhUZUn/dB5nLTJRsjl95G4=`) EQUAL the RFC 7677 section 3 values, with Python and with OpenSSL. The record is therefore valid.
   Normalize() is the identity for the ASCII password `pencil`; SASLprep is not exercised.
4. Timing of PBKDF2-HMAC-SHA-256, 600000 iterations, 32 bytes, password/salt "password"/"salt": Python `hashlib.pbkdf2_hmac` 0.14 s;
   OpenSSL 4.1.0 `openssl kdf` 0.05 s including process start. The 100000-iteration case took 0.02 s in Python and 0.01 s in OpenSSL.

## Reproduce

Run from the package root (the directory that holds `tests/`). Needs `python3` and an `openssl` on PATH that prints `OpenSSL 3` or newer.

Fetch the sources again (public documents):

    T=$(mktemp -d)
    for n in 2104 4231 5869 8018 7914 5802 7677; do curl -fsSL https://www.rfc-editor.org/rfc/rfc$n.txt -o "$T/rfc$n.txt"; done
    ex() { tail -n +3 tests/vectors/rfc/rfc$1.txt > "$T/a"; sed -n "/^$2/,/^$3/p" "$T/rfc$1.txt" | sed '$d' > "$T/b"; diff -B "$T/a" "$T/b" >/dev/null && echo "rfc$1 identical" || echo "rfc$1 DIFF"; }
    ex 4231 '4\.  Test Vectors' '5\.  Security Considerations'
    ex 5869 'Appendix A\.  Test Vectors' "Authors' Addresses"
    ex 7914 '11\.  Test Vectors for PBKDF2' '12\.  Test Vectors for scrypt'
    ex 7677 '3\.  SCRAM-SHA-256' '4\.  Security Considerations'
    rm -rf "$T"

Each excerpt is the RFC text from the section heading up to (not including) the next top-level heading, minus trailing blank lines.

Single values with the two tools (HMAC-SHA-256, key `4a656665`, message "what do ya want for nothing?", RFC 4231 test case 2):

    python3 -I -c 'import hmac;print(hmac.new(bytes.fromhex("4a656665"),b"what do ya want for nothing?","sha256").hexdigest())'
    printf 'what do ya want for nothing?' | openssl mac -digest SHA256 -macopt hexkey:4a656665 HMAC
    # both print 5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843 (openssl in upper case)
    openssl kdf -keylen 32 -kdfopt digest:SHA256 -kdfopt hexpass:70617373776f7264 -kdfopt hexsalt:73616c74 -kdfopt iter:600000 -binary PBKDF2 | xxd -p -c 64
    python3 -I -c 'import hashlib;print(hashlib.pbkdf2_hmac("sha256",b"password",b"salt",600000,32).hex())'

Independent regeneration of the input patterns (awk), for example key(65) and msg(37):

    awk 'BEGIN{for(i=0;i<65;i++) printf "%02x", i%251; print ""}'
    awk 'BEGIN{for(i=0;i<37;i++) printf "%02x", (7*i+3)%256; print ""}'
    # compare with `key` of edge-hmac256-k65-m37 (its first 65 bytes) and `msg` of edge-hmac256-k1-m37 (the msg(37) hex is the same in every k*-m37 record)

Full check of every record (Python vs OpenSSL vs hand-written reference; prints per-file record counts and `TOTAL MISMATCHES: 0`):

    python3 -I - <<'PY'
import base64, hashlib, hmac, os, subprocess, sys, time

D = os.environ.get("VECDIR", "tests/vectors")

def records(path):
    recs, cur = [], {}
    for line in open(path, encoding="ascii").read().split("\n"):
        if line.startswith("#"):
            continue
        if line.strip() == "":
            if cur:
                recs.append(cur); cur = {}
            continue
        k, _, v = line.partition("=")
        cur[k.strip()] = v.strip()
    if cur:
        recs.append(cur)
    return recs

def ossl(args, inp=b""):
    r = subprocess.run(["openssl"] + args, input=inp, capture_output=True)
    if r.returncode:
        raise SystemExit("openssl failed: " + " ".join(args[:4]) + " " + r.stderr.decode()[:200])
    return r.stdout

def o_hmac(h, k, m):
    return ossl(["mac", "-digest", h, "-macopt", "hexkey:" + k.hex(), "-binary", "HMAC"], m)

def o_hkdf(h, ikm, salt, info, n, mode):
    return ossl(["kdf", "-keylen", str(n), "-kdfopt", "digest:" + h, "-kdfopt", "hexkey:" + ikm.hex(),
                 "-kdfopt", "hexsalt:" + salt.hex(), "-kdfopt", "hexinfo:" + info.hex(),
                 "-kdfopt", "mode:" + mode, "-binary", "HKDF"])

def o_pbkdf2(h, pw, salt, c, n):
    return ossl(["kdf", "-keylen", str(n), "-kdfopt", "digest:" + h, "-kdfopt", "hexpass:" + pw.hex(),
                 "-kdfopt", "hexsalt:" + salt.hex(), "-kdfopt", "iter:" + str(c), "-binary", "PBKDF2"])

def p_hkdf(h, ikm, salt, info, n):
    hl = hashlib.new(h).digest_size
    prk = hmac.new(salt or b"\0" * hl, ikm, h).digest()
    t = okm = b""
    i = 1
    while len(okm) < n:
        t = hmac.new(prk, t + info + bytes([i]), h).digest(); okm += t; i += 1
    return prk, okm[:n]

def ref_pads(h, key):
    bs = hashlib.new(h).block_size
    if len(key) > bs:
        key = hashlib.new(h, key).digest()
    key = key.ljust(bs, b"\0")
    return (hashlib.new(h, bytes(b ^ 0x36 for b in key)), hashlib.new(h, bytes(b ^ 0x5C for b in key)))

def ref_hmac(h, key, msg):  # RFC 2104 section 2, written out by hand (third check)
    i, o = ref_pads(h, key)
    i = i.copy(); i.update(msg); o = o.copy(); o.update(i.digest()); return o.digest()

def ref_hkdf(h, ikm, salt, info, n):
    hl = hashlib.new(h).digest_size
    prk = ref_hmac(h, salt if salt else b"\0" * hl, ikm)
    t = b""; okm = b""
    for c in range(1, -(-n // hl) + 1):
        t = ref_hmac(h, prk, t + info + bytes([c])); okm += t
    return prk, okm[:n]

def ref_pbkdf2(h, pw, salt, c, n):  # RFC 8018 section 5.2, written out by hand
    hl = hashlib.new(h).digest_size
    i0, o0 = ref_pads(h, pw)
    def prf(m):
        i = i0.copy(); i.update(m); o = o0.copy(); o.update(i.digest()); return o.digest()
    out = b""
    for blk in range(1, -(-n // hl) + 1):
        u = prf(salt + blk.to_bytes(4, "big")); acc = int.from_bytes(u, "big")
        for _ in range(c - 1):
            u = prf(u); acc ^= int.from_bytes(u, "big")
        out += acc.to_bytes(hl, "big")
    return out[:n]

bad = 0
def check(file, rec, what, expected, *got):
    global bad
    for tool, g in zip(("python", "openssl", "reference"), got):
        if g != expected:
            bad += 1
            print("MISMATCH", file, rec["name"], what, tool, expected.hex()[:40], g.hex()[:40])

H = bytes.fromhex
for fam, h in (("hmac_sha256", "sha256"),):
    n = 0
    for r in records(f"{D}/{fam}.tv"):
        k, m, out = H(r["key"]), H(r["msg"]), H(r["out"])
        t = int(r.get("out_len", len(out)))
        assert len(out) == t
        check(fam, r, "out", out, hmac.new(k, m, h).digest()[:t], o_hmac(h, k, m)[:t], ref_hmac(h, k, m)[:t]); n += 1
    print(fam, n, "records")
n = 0
for r in records(f"{D}/hkdf_sha256.tv"):
    ikm, salt, info, L = H(r["ikm"]), H(r["salt"]), H(r["info"]), int(r["len"])
    prk, okm = p_hkdf("sha256", ikm, salt, info, L)
    rprk, rokm = ref_hkdf("sha256", ikm, salt, info, L)
    check("hkdf", r, "prk", H(r["prk"]), prk, o_hkdf("SHA256", ikm, salt, info, 32, "EXTRACT_ONLY"), rprk)
    check("hkdf", r, "okm", H(r["okm"]), okm, o_hkdf("SHA256", ikm, salt, info, L, "EXTRACT_AND_EXPAND"), rokm)
    assert len(H(r["okm"])) == L; n += 1
print("hkdf_sha256", n, "records")
for fam, h in (("pbkdf2_sha256", "sha256"),):
    n = 0
    for r in records(f"{D}/{fam}.tv"):
        pw, salt, c, L = H(r["password"]), H(r["salt"]), int(r["iterations"]), int(r["len"])
        t0 = time.time()
        a = hashlib.pbkdf2_hmac(h, pw, salt, c, L); t1 = time.time()
        b = o_pbkdf2(h.upper(), pw, salt, c, L); t2 = time.time()
        check(fam, r, "out", H(r["out"]), a, b, ref_pbkdf2(h, pw, salt, c, L)); n += 1
        if c >= 600000:
            print("  %s c=%d python %.3fs openssl(CLI incl. process start) %.3fs" % (r["name"], c, t1 - t0, t2 - t1))
    print(fam, n, "records")
r = records(f"{D}/scram_sha256.tv")[0]
salt = base64.b64decode(r["salt_b64"], validate=True)
assert salt.hex() == r["salt"]
am = (r["client_first_bare"] + "," + r["server_first"] + "," + r["client_final_without_proof"]).encode()
assert am.decode() == r["auth_message"]
for tool in ("python", "openssl"):
    if tool == "python":
        sp = hashlib.pbkdf2_hmac("sha256", r["password"].encode(), salt, int(r["iterations"]), 32)
        hm = lambda k, m: hmac.new(k, m, "sha256").digest()
        sha = lambda x: hashlib.sha256(x).digest()
    else:
        sp = o_pbkdf2("SHA256", r["password"].encode(), salt, int(r["iterations"]), 32)
        hm = lambda k, m: o_hmac("sha256", k, m)
        sha = lambda x: ossl(["dgst", "-sha256", "-binary"], x)
    ck = hm(sp, b"Client Key"); sk = sha(ck); cs = hm(sk, am)
    proof = bytes(a ^ b for a, b in zip(ck, cs)); srvk = hm(sp, b"Server Key"); ss = hm(srvk, am)
    ok = (sp.hex() == r["salted_password"] and ck.hex() == r["client_key"] and sk.hex() == r["stored_key"]
          and cs.hex() == r["client_signature"] and srvk.hex() == r["server_key"]
          and proof.hex() == r["client_proof"] and base64.b64encode(proof).decode() == r["client_proof_b64"]
          and ss.hex() == r["server_signature"] and base64.b64encode(ss).decode() == r["server_signature_b64"])
    print("scram_sha256", tool, "reproduces RFC 7677 proof and signature and all intermediates:", ok)
    bad += (not ok)
print("TOTAL MISMATCHES:", bad)
sys.exit(1 if bad else 0)
PY

If a record ever mismatches, the output names file, record and tool. Do not "fix" the vector from the library's output; re-read the RFC excerpt first.
