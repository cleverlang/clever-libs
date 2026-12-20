//! Apples-to-apples Rust Tokio 1.x reference benchmarks for `cleverio`.
//!
//! Workloads:
//!   - task_spawn <N>                : N structured tasks via tokio::task::JoinSet
//!   - mpsc_1to1 <N>                 : N messages 1->1 over tokio::sync::mpsc::channel(256)
//!   - mpsc_8to1 <N>                 : N total messages (8 producers -> 1 consumer), cap 256
//!   - actor_rpc <N>                 : N request-reply RPCs (actor task + oneshot reply)
//!   - timer_storm <N>               : N concurrent tokio::time::sleep timers (1..50 ms spread)
//!   - tcp_echo <PORT> <MAX_CONNS>   : Tokio async TCP echo server (4 KiB buffer, TCP_NODELAY)
//!
//! Environment: TOKIO_WORKERS=N (default: available_parallelism).

use std::time::{Duration, Instant};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpListener;
use tokio::sync::{mpsc, oneshot};
use tokio::task::JoinSet;

#[inline(always)]
fn mix(x: u64) -> u64 {
    let mut v = x.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
    v ^= v >> 33;
    v
}

async fn bench_task_spawn(n: u64) -> u64 {
    let mut set = JoinSet::new();
    for i in 0..n {
        set.spawn(async move { mix(i) });
    }
    let mut sum = 0u64;
    while let Some(res) = set.join_next().await {
        sum = sum.wrapping_add(res.unwrap());
    }
    sum
}

async fn bench_mpsc_1to1(n: u64) -> u64 {
    let (tx, mut rx) = mpsc::channel::<u64>(256);
    let prod = tokio::spawn(async move {
        for i in 0..n {
            tx.send(i.wrapping_add(1)).await.unwrap();
        }
    });
    let cons = tokio::spawn(async move {
        let mut s = 0u64;
        for _ in 0..n {
            s = s.wrapping_add(rx.recv().await.unwrap());
        }
        s
    });
    prod.await.unwrap();
    cons.await.unwrap()
}

async fn bench_mpsc_8to1(total: u64) -> u64 {
    let producers = 8u64;
    let per_prod = total / producers;
    let actual_total = per_prod * producers;
    let (tx, mut rx) = mpsc::channel::<u64>(256);
    let mut hs = Vec::with_capacity(producers as usize);
    for p in 0..producers {
        let txp = tx.clone();
        hs.push(tokio::spawn(async move {
            let base = p * per_prod;
            for i in 0..per_prod {
                txp.send(base.wrapping_add(i).wrapping_add(1)).await.unwrap();
            }
        }));
    }
    drop(tx);
    let cons = tokio::spawn(async move {
        let mut s = 0u64;
        for _ in 0..actual_total {
            s = s.wrapping_add(rx.recv().await.unwrap());
        }
        s
    });
    for h in hs {
        h.await.unwrap();
    }
    cons.await.unwrap()
}

enum RpcMsg {
    Add(u64, oneshot::Sender<u64>),
    Get(oneshot::Sender<u64>),
}

async fn bench_actor_rpc(n: u64) -> u64 {
    let (tx, mut rx) = mpsc::unbounded_channel::<RpcMsg>();
    let actor = tokio::spawn(async move {
        let mut acc = 0u64;
        while let Some(msg) = rx.recv().await {
            match msg {
                RpcMsg::Add(v, reply) => {
                    acc = acc.wrapping_add(v);
                    let _ = reply.send(acc);
                }
                RpcMsg::Get(reply) => {
                    let _ = reply.send(acc);
                }
            }
        }
    });
    let mut last = 0u64;
    for i in 0..n {
        let (rtx, rrx) = oneshot::channel();
        tx.send(RpcMsg::Add(i.wrapping_add(1), rtx)).unwrap();
        last = rrx.await.unwrap();
    }
    let (rtx, rrx) = oneshot::channel();
    tx.send(RpcMsg::Get(rtx)).unwrap();
    let final_acc = rrx.await.unwrap();
    drop(tx);
    actor.await.unwrap();
    last ^ final_acc.wrapping_mul(31)
}

async fn bench_timer_storm(n: u64) -> u64 {
    let mut set = JoinSet::new();
    for i in 0..n {
        let ms = 1 + (i.wrapping_mul(17) % 50);
        set.spawn(async move {
            tokio::time::sleep(Duration::from_millis(ms)).await;
            ms
        });
    }
    let mut sum = 0u64;
    while let Some(res) = set.join_next().await {
        sum = sum.wrapping_add(res.unwrap());
    }
    sum
}

async fn run_tcp_echo(port: u16, max_conns: u64) {
    let listener = TcpListener::bind(("127.0.0.1", port)).await.unwrap();
    let local_port = listener.local_addr().unwrap().port();
    eprintln!("READY {}", local_port);
    let mut set = JoinSet::new();
    for _ in 0..max_conns {
        let (mut socket, _) = listener.accept().await.unwrap();
        let _ = socket.set_nodelay(true);
        set.spawn(async move {
            let mut buf = [0u8; 4096];
            let mut echoed = 0u64;
            loop {
                match socket.read(&mut buf).await {
                    Ok(0) => break,
                    Ok(n) => {
                        if socket.write_all(&buf[..n]).await.is_err() {
                            break;
                        }
                        echoed += n as u64;
                    }
                    Err(_) => break,
                }
            }
            echoed
        });
    }
    let mut total = 0u64;
    while let Some(res) = set.join_next().await {
        total += res.unwrap_or(0);
    }
    println!("ECHOED {}", total);
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        eprintln!("usage: tokio_bench <bench> <arg> [reps]");
        std::process::exit(2);
    }
    let workers: usize = std::env::var("TOKIO_WORKERS")
        .ok()
        .and_then(|v| v.parse().ok())
        .unwrap_or_else(|| std::thread::available_parallelism().map(|n| n.get()).unwrap_or(1));

    let rt = tokio::runtime::Builder::new_multi_thread()
        .worker_threads(workers)
        .enable_all()
        .build()
        .unwrap();

    if args[1] == "tcp_echo" {
        let port: u16 = args[2].parse().unwrap();
        let max_conns: u64 = args.get(3).and_then(|s| s.parse().ok()).unwrap_or(1000);
        rt.block_on(run_tcp_echo(port, max_conns));
        return;
    }

    let n: u64 = args[2].parse().unwrap();
    let reps: usize = args.get(3).and_then(|s| s.parse().ok()).unwrap_or(1);
    let mut best = f64::MAX;
    let mut checksum = 0u64;
    for _ in 0..reps {
        let t0 = Instant::now();
        checksum = rt.block_on(async {
            match args[1].as_str() {
                "task_spawn" => bench_task_spawn(n).await,
                "mpsc_1to1" => bench_mpsc_1to1(n).await,
                "mpsc_8to1" => bench_mpsc_8to1(n).await,
                "actor_rpc" => bench_actor_rpc(n).await,
                "timer_storm" => bench_timer_storm(n).await,
                other => panic!("unknown bench: {}", other),
            }
        });
        let dt = t0.elapsed().as_secs_f64();
        if dt < best {
            best = dt;
        }
    }
    println!("{} {} {} {:.6}", args[1], n, checksum, best);
}
