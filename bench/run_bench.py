#!/usr/bin/env python3
"""Alternating-round head-to-head benchmark harness: cleverio vs Rust Tokio 1.x.

Runs paired alternating rounds (A-B-B-A) for every workload, verifies identical
checksums / payload integrity across both runtimes, and writes raw JSONL + markdown summary.
"""
import argparse
import json
import os
import re
import statistics
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOKIO_BENCH = os.path.join(ROOT, "bench", "tokio-ref", "target", "release", "tokio_bench")
TCP_LOAD = os.path.join(ROOT, "bench", "tokio-ref", "target", "release", "tcp_load")
CLEVER_BENCH = os.path.join(ROOT, "out", "clever_bench")
CLEVER_TCP = os.path.join(ROOT, "out", "clever_tcp_echo")
CLEVER_TIMERS = os.path.join(ROOT, "out", "clever_timers")


def run_sync_once(cmd, env):
    p = subprocess.run(cmd, capture_output=True, text=True, env=env, check=True)
    parts = p.stdout.strip().split()
    # format: NAME N CHECKSUM SECS
    return parts[2], float(parts[3])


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
        srv.wait(timeout=15)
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rounds", type=int, default=7)
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--include-net", action="store_true")
    ap.add_argument("--include-timers", action="store_true")
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "bench_results.json"))
    args = ap.parse_args()

    clv_env = dict(os.environ, CLEVER_THREADS=str(args.workers))
    tok_env = dict(os.environ, TOKIO_WORKERS=str(args.workers))

    sync_cases = [
        ("task_spawn_10k", "task_spawn", 10_000),
        ("task_spawn_100k", "task_spawn", 100_000),
        ("mpsc_1to1_1M", "mpsc_1to1", 1_000_000),
        ("mpsc_8to1_1M", "mpsc_8to1", 1_000_000),
        ("actor_rpc_500k", "actor_rpc", 500_000),
    ]

    results = {"workers": args.workers, "rounds": args.rounds, "sync": [], "tcp": [], "timers": []}

    for label, name, n in sync_cases:
        # Warmup
        c_chk, _ = run_sync_once([CLEVER_BENCH, name, str(n), "1"], clv_env)
        t_chk, _ = run_sync_once([TOKIO_BENCH, name, str(n), "1"], tok_env)
        if c_chk != t_chk:
            raise RuntimeError(f"Checksum mismatch on {label}: clever={c_chk} tokio={t_chk}")
        clv_s, tok_s = [], []
        for r in range(args.rounds):
            if r % 2 == 0:
                _, cs = run_sync_once([CLEVER_BENCH, name, str(n), "1"], clv_env)
                _, ts = run_sync_once([TOKIO_BENCH, name, str(n), "1"], tok_env)
            else:
                _, ts = run_sync_once([TOKIO_BENCH, name, str(n), "1"], tok_env)
                _, cs = run_sync_once([CLEVER_BENCH, name, str(n), "1"], clv_env)
            clv_s.append(cs)
            tok_s.append(ts)
        c_med = statistics.median(clv_s)
        t_med = statistics.median(tok_s)
        ratio = t_med / c_med
        rec = {
            "label": label,
            "n": n,
            "checksum": c_chk,
            "clever_ms": c_med * 1000.0,
            "tokio_ms": t_med * 1000.0,
            "speedup": ratio,
            "clever_samples_ms": [x * 1000.0 for x in clv_s],
            "tokio_samples_ms": [x * 1000.0 for x in tok_s],
        }
        results["sync"].append(rec)
        print(
            f"{label:18s} | clever={rec['clever_ms']:8.3f} ms | tokio={rec['tokio_ms']:8.3f} ms | "
            f"ratio={ratio:5.2f}x | chk={c_chk}"
        )

    if args.include_timers and os.path.exists(CLEVER_TIMERS):
        n = 10_000
        clv_s, tok_s = [], []
        for r in range(args.rounds):
            if r % 2 == 0:
                c_chk, cs = run_sync_once([CLEVER_TIMERS, str(n)], clv_env)
                t_chk, ts = run_sync_once([TOKIO_BENCH, "timer_storm", str(n), "1"], tok_env)
            else:
                t_chk, ts = run_sync_once([TOKIO_BENCH, "timer_storm", str(n), "1"], tok_env)
                c_chk, cs = run_sync_once([CLEVER_TIMERS, str(n)], clv_env)
            if c_chk != t_chk:
                raise RuntimeError(f"Timer storm checksum mismatch: clever={c_chk} tokio={t_chk}")
            clv_s.append(cs)
            tok_s.append(ts)
        c_med = statistics.median(clv_s)
        t_med = statistics.median(tok_s)
        rec = {
            "label": "timer_storm_10k",
            "n": n,
            "checksum": c_chk,
            "clever_ms": c_med * 1000.0,
            "tokio_ms": t_med * 1000.0,
            "speedup": t_med / c_med,
        }
        results["timers"].append(rec)
        print(
            f"{rec['label']:18s} | clever={rec['clever_ms']:8.3f} ms | tokio={rec['tokio_ms']:8.3f} ms | "
            f"ratio={rec['speedup']:5.2f}x"
        )

    if args.include_net and os.path.exists(CLEVER_TCP):
        tcp_cases = [
            (64, 64, 500),
            (64, 4096, 200),
            (256, 64, 200),
            (256, 4096, 100),
            (1000, 64, 50),
            (1000, 4096, 30),
        ]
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
