#!/usr/bin/env python3
"""The benchmark corpora, deterministic: from a cleverlang checkout at a pinned commit
(`git show`, so the working tree's state does not matter) and from seeded generators.

    bench/corpus.py OUTDIR [CLEVERLANG] [COMMIT]

  prose   the Markdown files (English technical prose), sorted by path, 1.5 MiB
  code    .clv and .lean sources, sorted by path, 4 MiB
  json    .json files, sorted by path, 2 MiB
  logs    4 MiB of synthetic web-server log lines (seed 1): timestamps, levels, IPv4
          addresses, e-mail addresses, URLs, hex ids, key=value pairs
  random  4 MiB of uniformly random bytes (seed 2)

Prints each file's SHA-256 so a run's log pins its inputs.
"""
import hashlib, os, random, subprocess, sys

out = sys.argv[1]
lang = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "cleverlang")
commit = sys.argv[3] if len(sys.argv) > 3 else "2dc97bc7"
os.makedirs(out, exist_ok=True)
MiB = 1 << 20


def from_repo(suffixes, size):
    files = subprocess.run(["git", "-C", lang, "ls-tree", "-r", "--name-only", commit],
                           capture_output=True, text=True, check=True).stdout.split()
    buf = bytearray()
    for f in sorted(files):
        if f.endswith(suffixes):
            buf += subprocess.run(["git", "-C", lang, "show", f"{commit}:{f}"], capture_output=True, check=True).stdout
            if len(buf) >= size:
                break
    return bytes(buf[:size])


def logs(size):
    r = random.Random(1)
    first = ["alice", "bob", "carol", "dave", "erin", "frank", "grace", "heidi", "ivan", "judy", "mallory", "oscar"]
    last = ["smith", "jones", "lee", "kim", "garcia", "chen", "patel", "nguyen", "muller", "rossi"]
    hosts = ["example.com", "mail.example.org", "corp.test", "users.example.net", "dev.local"]
    paths = ["/api/v1/users", "/api/v1/orders", "/static/app.js", "/login", "/search", "/api/v2/items", "/health"]
    levels = ["INFO", "INFO", "INFO", "DEBUG", "WARN", "ERROR"]
    msgs = ["request served", "cache miss", "retrying upstream", "connection reset by peer", "timeout after 30s",
            "user logged in", "permission denied", "slow query detected", "warning: deprecated endpoint"]
    lines = []
    total = 0
    while total < size:
        ts = f"2026-{r.randint(1, 12):02d}-{r.randint(1, 28):02d}T{r.randint(0, 23):02d}:{r.randint(0, 59):02d}:{r.randint(0, 59):02d}.{r.randint(0, 999):03d}Z"
        ip = ".".join(str(r.randint(1, 254)) for _ in range(4))
        email = f"{r.choice(first)}.{r.choice(last)}{r.randint(1, 99)}@{r.choice(hosts)}"
        path = f"{r.choice(paths)}/{r.randint(1, 99999)}"
        status = r.choice([200, 200, 200, 201, 204, 301, 304, 400, 403, 404, 500, 503])
        line = (f"{ts} {r.choice(levels):5} [worker-{r.randint(0, 31):02d}] {ip} - {email} "
                f"\"{r.choice(['GET', 'POST', 'PUT', 'DELETE'])} {path}?page={r.randint(1, 50)} HTTP/1.1\" {status} "
                f"{r.randint(100, 99999)} 0x{r.getrandbits(32):08x} https://{r.choice(hosts)}{r.choice(paths)} "
                f"req_id={r.getrandbits(48):012x} duration={r.randint(1, 3000)}ms msg=\"{r.choice(msgs)}\"\n")
        lines.append(line)
        total += len(line)
    return "".join(lines).encode()[:size]


corpora = {
    "prose": from_repo((".md",), 3 * MiB // 2),
    "code": from_repo((".clv", ".lean"), 4 * MiB),
    "json": from_repo((".json",), 2 * MiB),
    "logs": logs(4 * MiB),
    "random": random.Random(2).randbytes(4 * MiB),
}
for name, data in corpora.items():
    with open(os.path.join(out, name), "wb") as f:
        f.write(data)
    print(f"{hashlib.sha256(data).hexdigest()}  {name} ({len(data)} bytes)")
