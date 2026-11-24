//! Standalone concurrent TCP echo load generator used identically against BOTH
//! `cleverio` and `tokio` echo servers for apples-to-apples throughput & latency measurement.
//!
//! Usage: tcp_load <PORT> <CONNS> <PAYLOAD_BYTES> <ROUNDS_PER_CONN>
//! Output: "TCP_LOAD conns=<C> payload=<B> rounds=<R> total_msgs=<M> secs=<S> rps=<RPS> p50_us=<P50> p99_us=<P99>"

use std::sync::Arc;
use std::time::Instant;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::sync::Barrier;
use tokio::task::JoinSet;

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() != 5 {
        eprintln!("usage: tcp_load <PORT> <CONNS> <PAYLOAD_BYTES> <ROUNDS_PER_CONN>");
        std::process::exit(2);
    }
    let port: u16 = args[1].parse().unwrap();
    let conns: usize = args[2].parse().unwrap();
    let payload_len: usize = args[3].parse().unwrap();
    let rounds: usize = args[4].parse().unwrap();

    let workers: usize = std::env::var("LOAD_WORKERS")
        .ok()
        .and_then(|v| v.parse().ok())
        .unwrap_or(4);

    let rt = tokio::runtime::Builder::new_multi_thread()
        .worker_threads(workers)
        .enable_all()
        .build()
        .unwrap();

    rt.block_on(async move {
        let mut payload = vec![0u8; payload_len];
        for (i, b) in payload.iter_mut().enumerate() {
            *b = ((i * 31 + 7) & 0xFF) as u8;
        }
        let payload = Arc::new(payload);
        let ready = Arc::new(Barrier::new(conns + 1));
        let mut set = JoinSet::new();

        for c in 0..conns {
            let p = payload.clone();
            let bar = ready.clone();
            set.spawn(async move {
                let mut stream = TcpStream::connect(("127.0.0.1", port))
                    .await
                    .unwrap_or_else(|e| panic!("conn {} connect failed: {}", c, e));
                let _ = stream.set_nodelay(true);
                bar.wait().await;
                let mut rx = vec![0u8; p.len()];
                let mut lats = Vec::with_capacity(rounds);
                for _ in 0..rounds {
                    let t0 = Instant::now();
                    stream.write_all(&p).await.expect("write_all failed");
                    stream.read_exact(&mut rx).await.expect("read_exact failed");
                    let dt = t0.elapsed().as_nanos() as u64;
                    if rx != *p {
                        panic!("echo payload mismatch on conn {}", c);
                    }
                    lats.push(dt);
                }
                let _ = stream.shutdown().await;
                lats
            });
        }

        // Wait until all `conns` connections are established simultaneously before timing!
        ready.wait().await;
        let t_start = Instant::now();

        let mut all_lats = Vec::with_capacity(conns * rounds);
        while let Some(res) = set.join_next().await {
            all_lats.extend(res.unwrap());
        }
        let secs = t_start.elapsed().as_secs_f64();
        all_lats.sort_unstable();
        let p50_us = all_lats[all_lats.len() / 2] as f64 / 1000.0;
        let p99_us = all_lats[(all_lats.len() * 99) / 100] as f64 / 1000.0;
        let total_msgs = conns * rounds;
        let rps = (total_msgs as f64) / secs;
        println!(
            "TCP_LOAD conns={} payload={} rounds={} total_msgs={} secs={:.6} rps={:.1} p50_us={:.1} p99_us={:.1}",
            conns, payload_len, rounds, total_msgs, secs, rps, p50_us, p99_us
        );
    });
}
