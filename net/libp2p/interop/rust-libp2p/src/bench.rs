use std::hint::black_box;
use std::str::FromStr;
use std::time::{Duration, Instant};

use futures::{AsyncReadExt, AsyncWriteExt, StreamExt, channel::oneshot};
use libp2p::{
    Multiaddr, PeerId, SwarmBuilder,
    core::{
        muxing::StreamMuxerBox,
        transport::{MemoryTransport, Transport},
        upgrade,
    },
    gossipsub::{
        self, IdentTopic, MessageAuthenticity, PeerScoreParams, PeerScoreThresholds,
        TopicScoreParams, ValidationMode,
    },
    identity,
    kad::{self, store::MemoryStore},
    plaintext,
    yamux as libp2p_yamux_cfg,
};
use prost::Message as ProstMessage;

use crate::proto_pb::{dht_pb, gossipsub_pb, noise_pb};

pub fn peak_rss_kib() -> u64 {
    unsafe {
        let mut usage: libc::rusage = std::mem::zeroed();
        if libc::getrusage(libc::RUSAGE_SELF, &mut usage) == 0 {
            #[cfg(target_os = "macos")]
            {
                (usage.ru_maxrss as u64) / 1024
            }
            #[cfg(not(target_os = "macos"))]
            {
                usage.ru_maxrss as u64
            }
        } else {
            0
        }
    }
}

fn summarize(row: &str, iters: usize, bytes_per_op: usize, samples_ns: &mut [f64]) {
    samples_ns.sort_by(|a, b| a.partial_cmp(b).unwrap());
    let mid = samples_ns.len() / 2;
    let median = samples_ns[mid];
    let min = samples_ns[0];
    let max = samples_ns[samples_ns.len() - 1];
    let ops_sec = if median > 0.0 { 1e9 / median } else { 0.0 };
    let mib_sec = if bytes_per_op > 0 && median > 0.0 {
        (bytes_per_op as f64) / (median * 1e-9) / (1024.0 * 1024.0)
    } else {
        0.0
    };
    let rss = peak_rss_kib();
    println!(
        "BENCH_ROW {row} iters={iters} median_ns={median:.1} min_ns={min:.1} max_ns={max:.1} ops_sec={ops_sec:.1} mib_sec={mib_sec:.2} rss_kib={rss}"
    );
}

fn benchmark_seed(idx: u64) -> [u8; 32] {
    use sha2::{Digest, Sha256};
    let mut h = Sha256::new();
    h.update(b"bench-peer-seed:");
    h.update(idx.to_le_bytes());
    h.finalize().into()
}

fn deterministic_ed25519(idx: u64) -> identity::Keypair {
    let mut raw = benchmark_seed(idx);
    let sk = identity::ed25519::SecretKey::try_from_bytes(&mut raw).unwrap();
    identity::Keypair::from(identity::ed25519::Keypair::from(sk))
}

fn bench_noise_handshake(rounds: usize, iters: usize) {
    let params: snow::params::NoiseParams = "Noise_XX_25519_ChaChaPoly_SHA256".parse().unwrap();
    // Fixed fixtures for this benchmark only. Exclude seed preparation from timing.
    let static_i = benchmark_seed(3);
    let static_r = benchmark_seed(4);
    let eph_i = benchmark_seed(5);
    let eph_r = benchmark_seed(6);
    let id_i = deterministic_ed25519(1);
    let id_r = deterministic_ed25519(2);
    let id_i_pub_pb = id_i.public().encode_protobuf();
    let id_r_pub_pb = id_r.public().encode_protobuf();

    let mut samples = Vec::with_capacity(rounds);
    let mut msg1 = vec![0u8; 65535];
    let mut msg2 = vec![0u8; 65535];
    let mut msg3 = vec![0u8; 65535];
    let mut pay_buf = vec![0u8; 4096];

    for _ in 0..rounds {
        let t0 = Instant::now();
        let mut acc = 0usize;
        for _ in 0..iters {
            // Sign static keys per libp2p-noise spec ("noise-libp2p-static-key:" || static_pub)
            let mut to_sign_i = b"noise-libp2p-static-key:".to_vec();
            to_sign_i.extend_from_slice(&x25519_dalek::x25519(static_i, x25519_dalek::X25519_BASEPOINT_BYTES));
            let sig_i = id_i.sign(&to_sign_i).unwrap();

            let mut to_sign_r = b"noise-libp2p-static-key:".to_vec();
            to_sign_r.extend_from_slice(&x25519_dalek::x25519(static_r, x25519_dalek::X25519_BASEPOINT_BYTES));
            let sig_r = id_r.sign(&to_sign_r).unwrap();

            let payload_r = noise_pb::NoiseHandshakePayload {
                identity_key: id_r_pub_pb.clone(),
                identity_sig: sig_r,
                extensions: None,
            }
            .encode_to_vec();
            let payload_i = noise_pb::NoiseHandshakePayload {
                identity_key: id_i_pub_pb.clone(),
                identity_sig: sig_i,
                extensions: None,
            }
            .encode_to_vec();

            let mut init = snow::Builder::new(params.clone())
                .fixed_ephemeral_key_for_testing_only(&eph_i)
                .local_private_key(&static_i)
                .unwrap()
                .build_initiator()
                .unwrap();
            let mut resp = snow::Builder::new(params.clone())
                .fixed_ephemeral_key_for_testing_only(&eph_r)
                .local_private_key(&static_r)
                .unwrap()
                .build_responder()
                .unwrap();

            // -> e
            let n1 = init.write_message(&[], &mut msg1).unwrap();
            let _ = resp.read_message(&msg1[..n1], &mut pay_buf).unwrap();

            // <- e, ee, s, es + payload_r
            let n2 = resp.write_message(&payload_r, &mut msg2).unwrap();
            let p2 = init.read_message(&msg2[..n2], &mut pay_buf).unwrap();
            let dec_r = noise_pb::NoiseHandshakePayload::decode(&pay_buf[..p2]).unwrap();
            let r_pub = identity::PublicKey::try_decode_protobuf(&dec_r.identity_key).unwrap();
            let mut verify_r = b"noise-libp2p-static-key:".to_vec();
            verify_r.extend_from_slice(init.get_remote_static().unwrap());
            assert!(r_pub.verify(&verify_r, &dec_r.identity_sig));

            // -> s, se + payload_i
            let n3 = init.write_message(&payload_i, &mut msg3).unwrap();
            let p3 = resp.read_message(&msg3[..n3], &mut pay_buf).unwrap();
            let dec_i = noise_pb::NoiseHandshakePayload::decode(&pay_buf[..p3]).unwrap();
            let i_pub = identity::PublicKey::try_decode_protobuf(&dec_i.identity_key).unwrap();
            let mut verify_i = b"noise-libp2p-static-key:".to_vec();
            verify_i.extend_from_slice(resp.get_remote_static().unwrap());
            assert!(i_pub.verify(&verify_i, &dec_i.identity_sig));

            let _ti = init.into_transport_mode().unwrap();
            let _tr = resp.into_transport_mode().unwrap();
            acc = acc.wrapping_add(n1 + n2 + n3);
        }
        black_box(acc);
        let ns = t0.elapsed().as_nanos() as f64 / (iters as f64);
        samples.push(ns);
    }
    summarize("noise_handshake", iters, 0, &mut samples);
}

fn bench_noise_aead(row: &str, payload_len: usize, rounds: usize, iters: usize) {
    let params: snow::params::NoiseParams = "Noise_XX_25519_ChaChaPoly_SHA256".parse().unwrap();
    let static_i = snow::Builder::new(params.clone()).generate_keypair().unwrap();
    let static_r = snow::Builder::new(params.clone()).generate_keypair().unwrap();
    let mut init = snow::Builder::new(params.clone())
        .local_private_key(&static_i.private)
        .unwrap()
        .build_initiator()
        .unwrap();
    let mut resp = snow::Builder::new(params.clone())
        .local_private_key(&static_r.private)
        .unwrap()
        .build_responder()
        .unwrap();
    let mut tmp = vec![0u8; 65535];
    let mut pay = vec![0u8; 65535];
    let n1 = init.write_message(&[], &mut tmp).unwrap();
    resp.read_message(&tmp[..n1], &mut pay).unwrap();
    let n2 = resp.write_message(&[], &mut tmp).unwrap();
    init.read_message(&tmp[..n2], &mut pay).unwrap();
    let n3 = init.write_message(&[], &mut tmp).unwrap();
    resp.read_message(&tmp[..n3], &mut pay).unwrap();
    let mut ti = init.into_transport_mode().unwrap();
    let mut tr = resp.into_transport_mode().unwrap();

    let plain: Vec<u8> = (0..payload_len).map(|i| (i * 31 + 7) as u8).collect();
    let mut ct = vec![0u8; payload_len + 64];
    let mut out = vec![0u8; payload_len + 64];

    let mut samples = Vec::with_capacity(rounds);
    for _ in 0..rounds {
        let t0 = Instant::now();
        let mut acc = 0usize;
        for _ in 0..iters {
            let n = ti.write_message(black_box(&plain), &mut ct).unwrap();
            let m = tr.read_message(&ct[..n], &mut out).unwrap();
            acc = acc.wrapping_add(m + (out[0] as usize));
        }
        black_box(acc);
        let ns = t0.elapsed().as_nanos() as f64 / (iters as f64);
        samples.push(ns);
    }
    // Both encrypt + decrypt = 2x payload_len processed; report payload_len per round-trip op.
    summarize(row, iters, payload_len, &mut samples);
}

fn bench_yamux_mux_demux(rounds: usize, frames_per_iter: usize) {
    let rt = tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .build()
        .unwrap();
    let payload = vec![0xA5u8; 1024];
    let mut samples = Vec::with_capacity(rounds);

    for _ in 0..rounds {
        let elapsed_ns = rt.block_on(async {
            let (a, b) = tokio::io::duplex(256 * 1024);
            let a = futures_compat(a);
            let b = futures_compat(b);
            let mut client = yamux::Connection::new(a, yamux::Config::default(), yamux::Mode::Client);
            let mut server = yamux::Connection::new(b, yamux::Config::default(), yamux::Mode::Server);

            let (tx_done, rx_done) = oneshot::channel::<usize>();
            let total_bytes = frames_per_iter * payload.len();

            // Drive server accepting one stream and reading all bytes
            let srv_task = tokio::spawn(async move {
                let mut stream = futures::future::poll_fn(|cx| server.poll_next_inbound(cx))
                    .await
                    .unwrap()
                    .unwrap();
                let srv_driver = tokio::spawn(async move {
                    while let Some(res) =
                        futures::future::poll_fn(|cx| server.poll_next_inbound(cx)).await
                    {
                        if res.is_err() {
                            break;
                        }
                    }
                });
                let mut buf = vec![0u8; 16384];
                let mut got = 0usize;
                while got < total_bytes {
                    let n = stream.read(&mut buf).await.unwrap();
                    if n == 0 {
                        break;
                    }
                    got += n;
                }
                let _ = tx_done.send(got);
                srv_driver.abort();
            });

            let t0 = Instant::now();
            let mut out_stream = futures::future::poll_fn(|cx| client.poll_new_outbound(cx))
                .await
                .unwrap();
            let cli_driver = tokio::spawn(async move {
                while let Some(res) =
                    futures::future::poll_fn(|cx| client.poll_next_inbound(cx)).await
                {
                    if res.is_err() {
                        break;
                    }
                }
            });
            for _ in 0..frames_per_iter {
                out_stream.write_all(&payload).await.unwrap();
            }
            out_stream.flush().await.unwrap();
            out_stream.close().await.unwrap();
            let got = rx_done.await.unwrap();
            let dt = t0.elapsed().as_nanos() as f64;
            assert_eq!(got, total_bytes);
            cli_driver.abort();
            srv_task.abort();
            dt / (frames_per_iter as f64)
        });
        samples.push(elapsed_ns);
    }
    summarize("yamux_mux_demux_1k", frames_per_iter, 1024, &mut samples);
}

struct TokioCompat<T>(T);
fn futures_compat(s: tokio::io::DuplexStream) -> TokioCompat<tokio::io::DuplexStream> {
    TokioCompat(s)
}
impl<T: tokio::io::AsyncRead + Unpin> futures::AsyncRead for TokioCompat<T> {
    fn poll_read(
        mut self: std::pin::Pin<&mut Self>,
        cx: &mut std::task::Context<'_>,
        buf: &mut [u8],
    ) -> std::task::Poll<std::io::Result<usize>> {
        let mut rb = tokio::io::ReadBuf::new(buf);
        match tokio::io::AsyncRead::poll_read(std::pin::Pin::new(&mut self.0), cx, &mut rb) {
            std::task::Poll::Ready(Ok(())) => std::task::Poll::Ready(Ok(rb.filled().len())),
            std::task::Poll::Ready(Err(e)) => std::task::Poll::Ready(Err(e)),
            std::task::Poll::Pending => std::task::Poll::Pending,
        }
    }
}
impl<T: tokio::io::AsyncWrite + Unpin> futures::AsyncWrite for TokioCompat<T> {
    fn poll_write(
        mut self: std::pin::Pin<&mut Self>,
        cx: &mut std::task::Context<'_>,
        buf: &[u8],
    ) -> std::task::Poll<std::io::Result<usize>> {
        tokio::io::AsyncWrite::poll_write(std::pin::Pin::new(&mut self.0), cx, buf)
    }
    fn poll_flush(
        mut self: std::pin::Pin<&mut Self>,
        cx: &mut std::task::Context<'_>,
    ) -> std::task::Poll<std::io::Result<()>> {
        tokio::io::AsyncWrite::poll_flush(std::pin::Pin::new(&mut self.0), cx)
    }
    fn poll_close(
        mut self: std::pin::Pin<&mut Self>,
        cx: &mut std::task::Context<'_>,
    ) -> std::task::Poll<std::io::Result<()>> {
        tokio::io::AsyncWrite::poll_shutdown(std::pin::Pin::new(&mut self.0), cx)
    }
}

// Match loopback/duplex.clvr: two streams opened by each peer, 512
// individually written and checked blocks per direction on every stream.
const BLOCKS: u64 = 512;

fn duplex_block(client: bool, id: u64, seq: u64) -> [u8; 1024] {
    let mut block = [if client { 0xa5 } else { 0x5a }; 1024];
    block[..8].copy_from_slice(&id.to_le_bytes());
    block[8..16].copy_from_slice(&seq.to_le_bytes());
    block
}

async fn duplex_stream(stream: yamux::Stream, client: bool) {
    let id = u64::from(stream.id().val());
    let (mut rx, mut tx) = AsyncReadExt::split(stream);
    let send = async {
        for seq in 0..BLOCKS {
            tx.write_all(&duplex_block(client, id, seq)).await.unwrap();
        }
        tx.close().await.unwrap();
    };
    let receive = async {
        let mut block = [0u8; 1024];
        for seq in 0..BLOCKS {
            rx.read_exact(&mut block).await.unwrap();
            assert_eq!(block, duplex_block(!client, id, seq));
        }
        assert_eq!(rx.read(&mut block).await.unwrap(), 0);
    };
    tokio::join!(send, receive);
}

type TcpMux = yamux::Connection<TokioCompat<tokio::net::TcpStream>>;

async fn duplex_side(mut mux: TcpMux, client: bool) -> tokio::task::JoinHandle<()> {
    use futures::future::poll_fn;
    let mut streams = Vec::new();
    for _ in 0..2 {
        let stream = poll_fn(|cx| mux.poll_new_outbound(cx)).await.unwrap();
        streams.push(tokio::spawn(duplex_stream(stream, client)));
    }
    for _ in 0..2 {
        let stream = poll_fn(|cx| mux.poll_next_inbound(cx)).await.unwrap().unwrap();
        streams.push(tokio::spawn(duplex_stream(stream, client)));
    }
    // Keep polling the connection until *both* sides have received every FIN.
    let driver = tokio::spawn(async move {
        while let Some(Ok(_)) = poll_fn(|cx| mux.poll_next_inbound(cx)).await {}
    });
    for stream in streams {
        stream.await.unwrap();
    }
    driver
}

fn bench_yamux_duplex_tcp(rounds: usize) {
    let rt = tokio::runtime::Builder::new_current_thread().enable_all().build().unwrap();
    let ops = 8 * BLOCKS as usize;
    let mut samples = Vec::with_capacity(rounds);
    for _ in 0..rounds {
        samples.push(rt.block_on(async {
            let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
            let a = tokio::net::TcpStream::connect(listener.local_addr().unwrap()).await.unwrap();
            let (b, _) = listener.accept().await.unwrap();
            a.set_nodelay(true).unwrap();
            b.set_nodelay(true).unwrap();
            let client = TcpMux::new(TokioCompat(a), yamux::Config::default(), yamux::Mode::Client);
            let server = TcpMux::new(TokioCompat(b), yamux::Config::default(), yamux::Mode::Server);
            let start = Instant::now();
            let (a, b) = tokio::time::timeout(Duration::from_secs(10), async {
                tokio::join!(duplex_side(client, true), duplex_side(server, false))
            }).await.expect("Yamux TCP stalled");
            let elapsed = start.elapsed();
            a.abort();
            b.abort();
            let _ = tokio::join!(a, b);
            elapsed.as_nanos() as f64 / ops as f64
        }));
    }
    summarize("yamux_duplex_tcp_1k", ops, 1024, &mut samples);
}

fn bench_multiaddr_codec(rounds: usize, iters: usize) {
    let kp = deterministic_ed25519(42);
    let pid = PeerId::from(kp.public());
    let text = format!("/ip4/127.0.0.1/tcp/4001/p2p/{pid}");
    let mut samples = Vec::with_capacity(rounds);

    for _ in 0..rounds {
        let t0 = Instant::now();
        let mut acc = 0usize;
        for _ in 0..iters {
            let ma = Multiaddr::from_str(black_box(&text)).unwrap();
            let bin = ma.to_vec();
            let ma2 = Multiaddr::try_from(bin).unwrap();
            let s = ma2.to_string();
            acc = acc.wrapping_add(s.len());
        }
        black_box(acc);
        samples.push(t0.elapsed().as_nanos() as f64 / (iters as f64));
    }
    summarize("multiaddr_codec", iters, text.len(), &mut samples);
}

fn bench_peerid_ed25519(rounds: usize, iters: usize) {
    let kp = deterministic_ed25519(7);
    let pk = kp.public();
    let mut samples = Vec::with_capacity(rounds);

    for _ in 0..rounds {
        let t0 = Instant::now();
        let mut acc = 0usize;
        for _ in 0..iters {
            let pid = PeerId::from_public_key(black_box(&pk));
            let b58 = pid.to_base58();
            let pid2 = PeerId::from_str(&b58).unwrap();
            acc = acc.wrapping_add(pid2.to_bytes().len());
        }
        black_box(acc);
        samples.push(t0.elapsed().as_nanos() as f64 / (iters as f64));
    }
    summarize("peerid_ed25519", iters, 38, &mut samples);
}

fn bench_kad_routing(rounds: usize, queries: usize) {
    let local_id = PeerId::from(deterministic_ed25519(0).public());
    let peers: Vec<(PeerId, Multiaddr)> = (1..=256u64)
        .map(|i| {
            let pid = PeerId::from(deterministic_ed25519(i).public());
            let ma: Multiaddr = format!("/ip4/10.0.{}.{}/tcp/4001", (i >> 8) & 255, i & 255)
                .parse()
                .unwrap();
            (pid, ma)
        })
        .collect();
    let targets: Vec<_> = (1000..1000 + queries as u64)
        .map(|i| kad::KBucketKey::from(PeerId::from(deterministic_ed25519(i).public())))
        .collect();

    let mut samples_insert = Vec::with_capacity(rounds);
    let mut samples_lookup = Vec::with_capacity(rounds);

    for _ in 0..rounds {
        let mut kad = kad::Behaviour::new(local_id, MemoryStore::new(local_id));
        let t0 = Instant::now();
        for (pid, ma) in &peers {
            kad.add_address(pid, ma.clone());
        }
        let dt_ins = t0.elapsed().as_nanos() as f64 / (peers.len() as f64);
        samples_insert.push(dt_ins);

        let t1 = Instant::now();
        let mut acc = 0usize;
        for key in &targets {
            let mut cnt = 0usize;
            for p in kad.get_closest_local_peers(key).take(20) {
                acc = acc.wrapping_add(p.hashed_bytes()[0] as usize);
                cnt += 1;
            }
            acc = acc.wrapping_add(cnt);
        }
        black_box(acc);
        let dt_q = t1.elapsed().as_nanos() as f64 / (queries as f64);
        samples_lookup.push(dt_q);
    }
    summarize("kad_rt_insert_256", peers.len(), 0, &mut samples_insert);
    summarize("kad_rt_closest20", queries, 0, &mut samples_lookup);
}

fn bench_kad_codec(rounds: usize, iters: usize) {
    let mut closer = Vec::with_capacity(20);
    for i in 1..=20u64 {
        let pid = PeerId::from(deterministic_ed25519(i).public()).to_bytes();
        let ma: Multiaddr = "/ip4/127.0.0.1/tcp/4001".parse().unwrap();
        closer.push(dht_pb::Peer {
            id: pid,
            addrs: vec![ma.to_vec()],
            connection: dht_pb::ConnectionType::Connected as i32,
        });
    }
    let msg = dht_pb::Message {
        r#type: dht_pb::MessageType::FindNode as i32,
        cluster_level_raw: 0,
        key: vec![0x42u8; 32],
        record: None,
        closer_peers: closer,
        provider_peers: vec![],
    };
    let wire_len = msg.encoded_len();
    let mut buf = Vec::with_capacity(wire_len + 64);
    let mut samples = Vec::with_capacity(rounds);

    for _ in 0..rounds {
        let t0 = Instant::now();
        let mut acc = 0usize;
        for _ in 0..iters {
            buf.clear();
            msg.encode(&mut buf).unwrap();
            let dec = dht_pb::Message::decode(black_box(buf.as_slice())).unwrap();
            acc = acc.wrapping_add(dec.closer_peers.len());
        }
        black_box(acc);
        samples.push(t0.elapsed().as_nanos() as f64 / (iters as f64));
    }
    summarize("kad_wire_codec", iters, wire_len, &mut samples);
}

fn bench_gossipsub_rpc_codec(rounds: usize, iters: usize) {
    let from = PeerId::from(deterministic_ed25519(9).public()).to_bytes();
    let rpc = gossipsub_pb::Rpc {
        subscriptions: vec![gossipsub_pb::SubOpts {
            subscribe: Some(true),
            topic_id: Some("eth2/beacon_block/ssz_snappy".to_string()),
        }],
        publish: vec![gossipsub_pb::Message {
            from: Some(from.clone()),
            data: Some(vec![0x5Au8; 256]),
            seqno: Some(vec![0, 0, 0, 0, 0, 0, 0, 1]),
            topic: "eth2/beacon_block/ssz_snappy".to_string(),
            signature: Some(vec![0x11u8; 64]),
            key: None,
        }],
        control: Some(gossipsub_pb::ControlMessage {
            ihave: vec![gossipsub_pb::ControlIHave {
                topic_id: Some("eth2/beacon_block/ssz_snappy".to_string()),
                message_ids: vec![vec![0xAAu8; 32], vec![0xBBu8; 32]],
            }],
            iwant: vec![gossipsub_pb::ControlIWant {
                message_ids: vec![vec![0xCCu8; 32]],
            }],
            graft: vec![gossipsub_pb::ControlGraft {
                topic_id: Some("eth2/beacon_block/ssz_snappy".to_string()),
            }],
            prune: vec![gossipsub_pb::ControlPrune {
                topic_id: Some("eth2/beacon_block/ssz_snappy".to_string()),
                peers: vec![gossipsub_pb::PeerInfo {
                    peer_id: Some(from),
                    signed_peer_record: None,
                }],
                backoff: Some(60),
            }],
            idontwant: vec![gossipsub_pb::ControlIDontWant {
                message_ids: vec![vec![0xDDu8; 32], vec![0xEEu8; 32]],
            }],
        }),
    };
    let wire_len = rpc.encoded_len();
    let mut buf = Vec::with_capacity(wire_len + 64);
    let mut samples = Vec::with_capacity(rounds);

    for _ in 0..rounds {
        let t0 = Instant::now();
        let mut acc = 0usize;
        for _ in 0..iters {
            buf.clear();
            rpc.encode(&mut buf).unwrap();
            let dec = gossipsub_pb::Rpc::decode(black_box(buf.as_slice())).unwrap();
            acc = acc.wrapping_add(dec.publish.len() + dec.control.as_ref().map_or(0, |c| c.idontwant.len()));
        }
        black_box(acc);
        samples.push(t0.elapsed().as_nanos() as f64 / (iters as f64));
    }
    summarize("gossipsub_rpc_codec", iters, wire_len, &mut samples);
}

fn bench_gossipsub_engine(rounds: usize) {
    // Real libp2p-gossipsub 0.50.1 Behaviour with PeerScore enabled, 6 connected mesh peers
    // over in-memory MemoryTransport, publishing 10,000 messages + scoring queries!
    let rt = tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .build()
        .unwrap();

    let topic = IdentTopic::new("bench-topic");
    let n_peers = 6usize;
    let n_msgs = 10_000usize;

    let mut samples_fanout = Vec::with_capacity(rounds);
    let mut samples_score = Vec::with_capacity(rounds);

    rt.block_on(async {
        let make_node = |seed: u64| {
            let kp = deterministic_ed25519(seed);
            let transport = MemoryTransport::default()
                .upgrade(upgrade::Version::V1)
                .authenticate(plaintext::Config::new(&kp))
                .multiplex(libp2p_yamux_cfg::Config::default())
                .map(|(p, m), _| (p, StreamMuxerBox::new(m)))
                .boxed();
            let mut swarm = SwarmBuilder::with_existing_identity(kp.clone())
                .with_tokio()
                .with_other_transport(|_| transport)
                .unwrap()
                .with_behaviour(|_| {
                    let cfg = gossipsub::ConfigBuilder::default()
                        .heartbeat_interval(Duration::from_millis(50))
                        .validation_mode(ValidationMode::Anonymous)
                        .flood_publish(false)
                        .mesh_n(6)
                        .mesh_n_low(4)
                        .mesh_n_high(12)
                        .duplicate_cache_time(Duration::from_secs(60))
                        .connection_handler_queue_len(16_384)
                        .message_id_fn(|msg: &gossipsub::Message| {
                            use sha2::{Digest, Sha256};
                            let mut h = Sha256::new();
                            h.update(msg.topic.as_str().as_bytes());
                            h.update(&msg.data);
                            gossipsub::MessageId::from(h.finalize().as_slice())
                        })
                        .build()
                        .unwrap();
                    let mut gs: gossipsub::Behaviour = gossipsub::Behaviour::new(MessageAuthenticity::Anonymous, cfg).unwrap();
                    let mut params = PeerScoreParams::default();
                    params.topics.insert(topic.hash(), TopicScoreParams::default());
                    gs.with_peer_score(params, PeerScoreThresholds::default()).unwrap();
                    gs.subscribe(&topic).unwrap();
                    gs
                })
                .unwrap()
                .with_swarm_config(|c| c.with_idle_connection_timeout(Duration::from_secs(60)))
                .build();
            let addr: Multiaddr = format!("/memory/{}", 50000 + seed).parse().unwrap();
            swarm.listen_on(addr.clone()).unwrap();
            (swarm, addr)
        };

        for round_idx in 0..rounds {
            let base_port = 50000 + (round_idx as u64) * 32;
            let (mut pub_swarm, pub_addr) = make_node(base_port);
            let mut subs = Vec::with_capacity(n_peers);
            let mut sub_ids = Vec::with_capacity(n_peers);
            for i in 0..n_peers {
                let (mut s, _) = make_node(base_port + 1 + i as u64);
                sub_ids.push(*s.local_peer_id());
                s.dial(pub_addr.clone()).unwrap();
                subs.push(s);
            }

            // Pump swarms until all 6 peers are in pub_swarm's mesh for `topic`.
            let setup_deadline = Instant::now() + Duration::from_secs(5);
            while pub_swarm.behaviour().mesh_peers(&topic.hash()).count() < n_peers
                && Instant::now() < setup_deadline
            {
                while let Some(Some(_)) = pub_swarm.next().now_or_never() {}
                for s in &mut subs {
                    while let Some(Some(_)) = s.next().now_or_never() {}
                }
                tokio::time::sleep(Duration::from_millis(2)).await;
            }
            assert!(
                pub_swarm.behaviour().mesh_peers(&topic.hash()).count() == n_peers,
                "mesh failed to form: {}",
                pub_swarm.behaviour().mesh_peers(&topic.hash()).count()
            );

            let mut payload = vec![0x42u8; 256];
            let mut seq = (round_idx as u64) * 100_000;

            // Benchmark 10,000 publish() calls (SHA-256 msg-id + mcache + dup cache + 6-peer mesh fanout)
            let t0 = Instant::now();
            let mut ok_cnt = 0usize;
            for _ in 0..n_msgs {
                seq += 1;
                payload[0..8].copy_from_slice(&seq.to_le_bytes());
                pub_swarm
                    .behaviour_mut()
                    .publish(topic.clone(), payload.as_slice())
                    .expect("gossipsub publish must succeed");
                ok_cnt += 1;
            }
            let dt = t0.elapsed().as_nanos() as f64;
            assert_eq!(ok_cnt, n_msgs);
            black_box(ok_cnt);
            samples_fanout.push(dt / (n_msgs as f64));

            // Benchmark peer scoring evaluation across peers (10,000 score lookups + app score update)
            let score_iters = 10_000usize;
            let t1 = Instant::now();
            let mut sum = 0.0f64;
            for k in 0..score_iters {
                let pid = &sub_ids[k % n_peers];
                pub_swarm
                    .behaviour_mut()
                    .set_application_score(pid, (k & 7) as f64);
                if let Some(sc) = pub_swarm.behaviour().peer_score(pid) {
                    sum += sc;
                }
            }
            black_box(sum);
            samples_score.push(t1.elapsed().as_nanos() as f64 / (score_iters as f64));

            drop(subs);
            drop(pub_swarm);
        }
    });

    summarize("gossipsub_10k_fanout", n_msgs, 256, &mut samples_fanout);
    summarize("gossipsub_peer_score", 10_000, 0, &mut samples_score);
}

use futures::FutureExt;

pub fn run_bench(row: &str, rounds: usize) -> i32 {
    if !(1..=64).contains(&rounds) {
        eprintln!("rounds must be 1..64");
        return 2;
    }
    let mut matched = false;
    let all = row == "all";
    if all || row == "noise_handshake" {
        matched = true;
        bench_noise_handshake(rounds, 200);
    }
    if all || row == "noise_aead_64" {
        matched = true;
        bench_noise_aead("noise_aead_64", 64, rounds, 50_000);
    }
    if all || row == "noise_aead_1k" {
        matched = true;
        bench_noise_aead("noise_aead_1k", 1024, rounds, 20_000);
    }
    if all || row == "noise_aead_16k" {
        matched = true;
        bench_noise_aead("noise_aead_16k", 16384, rounds, 5_000);
    }
    if all || row == "noise_aead_64k" {
        matched = true;
        bench_noise_aead("noise_aead_64k", 65519, rounds, 1_000);
    }
    if all || row == "yamux_duplex_tcp_1k" {
        matched = true;
        bench_yamux_duplex_tcp(rounds);
    }
    if all || row == "yamux_mux_demux" || row == "yamux_mux_demux_1k" {
        matched = true;
        bench_yamux_mux_demux(rounds, 256);
    }
    if all || row == "multiaddr_codec" {
        matched = true;
        bench_multiaddr_codec(rounds, 20_000);
    }
    if all || row == "peerid_ed25519" {
        matched = true;
        bench_peerid_ed25519(rounds, 20_000);
    }
    if all || row == "kad_routing" || row == "kad_rt_insert_256" || row == "kad_rt_closest20" {
        matched = true;
        bench_kad_routing(rounds, 1_000);
    }
    if all || row == "kad_codec" || row == "kad_wire_codec" {
        matched = true;
        bench_kad_codec(rounds, 10_000);
    }
    if all || row == "gossipsub_rpc_codec" {
        matched = true;
        bench_gossipsub_rpc_codec(rounds, 10_000);
    }
    if all || row == "gossipsub_engine" || row == "gossipsub_10k_fanout" || row == "gossipsub_peer_score" {
        matched = true;
        bench_gossipsub_engine(rounds);
    }
    if !matched { eprintln!("unknown benchmark row"); return 2; }
    0
}
