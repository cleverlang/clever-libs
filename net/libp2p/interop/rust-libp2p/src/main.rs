mod bench;
mod peer;
mod proto_pb;

use std::env;

fn parse_arg(args: &[String], flag: &str) -> Option<String> {
    args.windows(2)
        .find(|w| w[0] == flag)
        .map(|w| w[1].clone())
}

fn has_flag(args: &[String], flag: &str) -> bool {
    args.iter().any(|a| a == flag)
}

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.len() < 2 {
        eprintln!("Usage: rust-libp2p-interop <serve|dial|bench> [options]");
        std::process::exit(2);
    }

    let code = match args[1].as_str() {
        "serve" => {
            let opts = peer::ServeOpts {
                tcp_port: parse_arg(&args, "--tcp-port")
                    .and_then(|s| s.parse().ok())
                    .unwrap_or(0),
                quic_port: parse_arg(&args, "--quic-port")
                    .and_then(|s| s.parse().ok())
                    .unwrap_or(0),
                topic: parse_arg(&args, "--topic")
                    .unwrap_or_else(|| "clever-libp2p-interop".to_string()),
                seed: parse_arg(&args, "--seed").and_then(|s| s.parse().ok()),
                timeout_secs: parse_arg(&args, "--timeout-secs")
                    .and_then(|s| s.parse().ok())
                    .unwrap_or(30),
                publish_on_sub: parse_arg(&args, "--publish-on-sub"),
                ready_file: parse_arg(&args, "--ready-file"),
            };
            let rt = tokio::runtime::Builder::new_multi_thread()
                .enable_all()
                .build()
                .unwrap();
            rt.block_on(peer::run_serve(opts))
        }
        "dial" => {
            let addr = parse_arg(&args, "--addr").expect("--addr required for dial");
            let opts = peer::DialOpts {
                addr,
                topic: parse_arg(&args, "--topic")
                    .unwrap_or_else(|| "clever-libp2p-interop".to_string()),
                seed: parse_arg(&args, "--seed").and_then(|s| s.parse().ok()),
                timeout_secs: parse_arg(&args, "--timeout-secs")
                    .and_then(|s| s.parse().ok())
                    .unwrap_or(15),
                publish: parse_arg(&args, "--publish"),
                kad_find: has_flag(&args, "--kad-find"),
                expect_identify: has_flag(&args, "--expect-identify"),
                expect_ping: has_flag(&args, "--expect-ping"),
                expect_gossip: has_flag(&args, "--expect-gossip"),
            };
            let rt = tokio::runtime::Builder::new_multi_thread()
                .enable_all()
                .build()
                .unwrap();
            rt.block_on(peer::run_dial(opts))
        }
        "bench" => {
            let mut row = "all";
            let mut rounds = 11;
            for pair in args[2..].chunks(2) {
                match pair {
                    [flag, value] if flag == "--row" => row = value,
                    [flag, value] if flag == "--rounds" => rounds = value.parse().unwrap_or(0),
                    _ => {
                        eprintln!("invalid benchmark arguments");
                        std::process::exit(2);
                    }
                }
            }
            bench::run_bench(row, rounds)
        }
        other => {
            eprintln!("Unknown subcommand: {other}");
            2
        }
    };

    std::process::exit(code);
}
