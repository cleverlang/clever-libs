#!/usr/bin/env python3
"""Alternating-round head-to-head benchmark harness: cleverio vs Rust Tokio 1.x.

Runs paired alternating rounds (A-B-B-A) for every workload, verifies identical
checksums and echoed payloads, and writes a JSON report.
"""
import argparse
import json
import os
import re
import statistics
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOKIO_BENCH = os.path.join(ROOT, "bench", "tokio-ref", "target", "release", "tokio_bench")
TCP_LOAD = os.path.join(ROOT, "bench", "tokio-ref", "target", "release", "tcp_load")
CLEVER_BENCH = os.path.join(ROOT, "out", "clever_bench")
CLEVER_TCP = os.path.join(ROOT, "out", "clever_tcp_echo")
CLEVER_TIMERS = os.path.join(ROOT, "out", "clever_timers")


def build():
    os.makedirs(os.path.join(ROOT, "out"), exist_ok=True)
    flags = ["--exe", "--llvm", "--cleverlibc", "--platform", "darwin-arm64", "--release"]
    for source, binary in (
        ("bench_main", CLEVER_BENCH),
        ("bench_timers", CLEVER_TIMERS),
        ("bench_tcp_echo", CLEVER_TCP),
    ):
        subprocess.run(
            ["./tools/clever.sh", "c", f"bench/clever/{source}.clvr", *flags, "-o", binary],
            cwd=ROOT, check=True,
        )
    subprocess.run(
        ["cargo", "build", "--locked", "--release", "--manifest-path", "bench/tokio-ref/Cargo.toml"],
        cwd=ROOT, check=True,
    )


def run_sync_once(binary, env, name, n):
    cmd = [binary, str(n)] if binary == CLEVER_TIMERS else [binary, name, str(n), "1"]
    output = subprocess.check_output(cmd, text=True, env=env, timeout=60)
    label, size, checksum, secs = output.split()
    if label != name or size != str(n) or not checksum.isdecimal() or not re.fullmatch(r"\d+\.\d{6}", secs):
        raise RuntimeError(f"Invalid result from {cmd}: {output!r}")
    return checksum, float(secs)


def run_paired(label, name, n, rounds, clv_env, tok_env):
    clever = CLEVER_TIMERS if name == "timer_storm" else CLEVER_BENCH
    pair = [(clever, clv_env), (TOKIO_BENCH, tok_env)]
    samples = {clever: [], TOKIO_BENCH: []}
    checksum = None
    for r in range(rounds + 1):
        for binary, env in pair:
            chk, secs = run_sync_once(binary, env, name, n)
            if checksum is not None and chk != checksum:
                raise RuntimeError(f"{label}: {binary} returned checksum {chk}, expected {checksum}")
            checksum = chk
            if r:  # the first pair is warmup only
                samples[binary].append(secs * 1000.0)
        pair.reverse()
    c_ms = statistics.median(samples[clever])
    t_ms = statistics.median(samples[TOKIO_BENCH])
    ratio = t_ms / c_ms
    print(f"{label:18s} | clever={c_ms:8.3f} ms | tokio={t_ms:8.3f} ms | ratio={ratio:5.2f}x | chk={checksum}")
    return {
        "label": label,
        "n": n,
        "checksum": checksum,
        "clever_ms": c_ms,
        "tokio_ms": t_ms,
        "speedup": ratio,
        "clever_samples_ms": samples[clever],
        "tokio_samples_ms": samples[TOKIO_BENCH],
    }


def run_tcp_once(server_cmd, env, conns, payload, rounds):
    srv = subprocess.Popen(
        server_cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        env=env,
    )
    try:
        ready = srv.stderr.readline().strip()
        m = re.match(r"READY\s+(\d+)", ready)
        if not m:
            err = srv.stderr.read()
            raise RuntimeError(f"server failed to start: ready={ready!r} stderr={err!r}")
        port = m.group(1)
        load_env = dict(os.environ, LOAD_WORKERS="4")
        lp = subprocess.run(
            [TCP_LOAD, port, str(conns), str(payload), str(rounds)],
            capture_output=True,
            text=True,
            env=load_env,
            timeout=60,
            check=True,
        )
        line = lp.stdout.strip()
        kv = dict(tok.split("=") for tok in line.split()[1:])
        stdout, stderr = srv.communicate(timeout=15)
        expected = conns * rounds * payload
        if srv.returncode or stdout.strip() != f"ECHOED {expected}" or int(kv["total_msgs"]) != conns * rounds:
            raise RuntimeError(f"{server_cmd}: expected {expected} echoed bytes, got {stdout!r}, {stderr!r}")
        return {
            "secs": float(kv["secs"]),
            "rps": float(kv["rps"]),
            "p50_us": float(kv["p50_us"]),
            "p99_us": float(kv["p99_us"]),
            "total_msgs": int(kv["total_msgs"]),
        }
    finally:
        if srv.poll() is None:
            srv.terminate()
            try:
                srv.wait(timeout=3)
            except subprocess.TimeoutExpired:
                srv.kill()
                srv.wait()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rounds", type=int, default=7)
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--quick", action="store_true", help="smaller workloads for release checks")
    ap.add_argument("--include-net", action="store_true")
    ap.add_argument("--include-timers", action="store_true")
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "bench_results.json"))
    args = ap.parse_args()
    if args.rounds < 1 or args.workers < 1:
        ap.error("--rounds and --workers must be positive")
    build()

    clv_env = dict(os.environ, CLEVER_THREADS=str(args.workers))
    tok_env = dict(os.environ, TOKIO_WORKERS=str(args.workers))

    sync_cases = [
        ("task_spawn_10k", "task_spawn", 10_000),
        ("task_spawn_100k", "task_spawn", 100_000),
        ("mpsc_1to1_1M", "mpsc_1to1", 1_000_000),
        ("mpsc_8to1_1M", "mpsc_8to1", 1_000_000),
        ("actor_rpc_500k", "actor_rpc", 500_000),
    ]

    if args.quick:
        sync_cases = [
            ("task_spawn_1k", "task_spawn", 1_000),
            ("task_spawn_10k", "task_spawn", 10_000),
            ("mpsc_1to1_100k", "mpsc_1to1", 100_000),
            ("mpsc_8to1_100k", "mpsc_8to1", 100_000),
            ("actor_rpc_5k", "actor_rpc", 5_000),
        ]
    results = {"workers": args.workers, "rounds": args.rounds, "sync": [], "tcp": [], "timers": []}
    for label, name, n in sync_cases:
        results["sync"].append(run_paired(label, name, n, args.rounds, clv_env, tok_env))
    if args.include_timers:
        results["timers"].append(run_paired("timer_storm_10k", "timer_storm", 10_000, args.rounds, clv_env, tok_env))

    if args.include_net:
        tcp_cases = [
            (64, 64, 500),
            (64, 4096, 200),
            (256, 64, 200),
            (256, 4096, 100),
            (1000, 64, 50),
            (1000, 4096, 30),
        ]
        if args.quick:
            tcp_cases = [(64, 64, 50), (64, 4096, 50)]
        for conns, payload, rds in tcp_cases:
            clv_runs, tok_runs = [], []
            for r in range(min(args.rounds, 5)):
                if r % 2 == 0:
                    cr = run_tcp_once([CLEVER_TCP, "0", str(conns)], clv_env, conns, payload, rds)
                    tr = run_tcp_once([TOKIO_BENCH, "tcp_echo", "0", str(conns)], tok_env, conns, payload, rds)
                else:
                    tr = run_tcp_once([TOKIO_BENCH, "tcp_echo", "0", str(conns)], tok_env, conns, payload, rds)
                    cr = run_tcp_once([CLEVER_TCP, "0", str(conns)], clv_env, conns, payload, rds)
                clv_runs.append(cr)
                tok_runs.append(tr)
            c_rps = statistics.median(x["rps"] for x in clv_runs)
            t_rps = statistics.median(x["rps"] for x in tok_runs)
            c_p50 = statistics.median(x["p50_us"] for x in clv_runs)
            t_p50 = statistics.median(x["p50_us"] for x in tok_runs)
            c_p99 = statistics.median(x["p99_us"] for x in clv_runs)
            t_p99 = statistics.median(x["p99_us"] for x in tok_runs)
            rec = {
                "label": f"tcp_echo_{conns}c_{payload}B",
                "conns": conns,
                "payload": payload,
                "rounds_per_conn": rds,
                "clever_rps": c_rps,
                "tokio_rps": t_rps,
                "ratio": c_rps / t_rps,
                "clever_p50_us": c_p50,
                "tokio_p50_us": t_p50,
                "clever_p99_us": c_p99,
                "tokio_p99_us": t_p99,
            }
            results["tcp"].append(rec)
            print(
                f"{rec['label']:20s} | clever={c_rps:9.0f} rps (p50={c_p50:5.1f}us p99={c_p99:6.1f}us) | "
                f"tokio={t_rps:9.0f} rps (p50={t_p50:5.1f}us p99={t_p99:6.1f}us) | ratio={rec['ratio']:.2f}x"
            )

    with open(args.out, "w") as f:
        json.dump(results, f, indent=2)
    print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
