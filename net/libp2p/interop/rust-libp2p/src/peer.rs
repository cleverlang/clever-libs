use std::io::Write;
use std::time::Duration;

use futures::StreamExt;
use libp2p::{
    Multiaddr, PeerId, Swarm, SwarmBuilder,
    gossipsub::{self, IdentTopic, MessageAuthenticity, ValidationMode},
    identify, identity,
    kad::{self, Mode, Record, RecordKey, store::{MemoryStore, RecordStore}},
    noise, ping,
    swarm::{NetworkBehaviour, SwarmEvent},
    tcp, yamux,
};
use sha2::{Digest, Sha256};

#[derive(NetworkBehaviour)]
struct InteropBehaviour {
    identify: identify::Behaviour,
    ping: ping::Behaviour,
    gossipsub: gossipsub::Behaviour,
    kad: kad::Behaviour<MemoryStore>,
}

pub fn make_keypair(seed: Option<u64>) -> identity::Keypair {
    match seed {
        Some(s) => {
            let mut h = Sha256::new();
            h.update(b"clever-libp2p-rust-interop-seed:");
            h.update(s.to_le_bytes());
            let mut raw = [0u8; 32];
            raw.copy_from_slice(&h.finalize());
            let sk = identity::ed25519::SecretKey::try_from_bytes(&mut raw)
                .expect("valid ed25519 secret key");
            identity::Keypair::from(identity::ed25519::Keypair::from(sk))
        }
        None => identity::Keypair::generate_ed25519(),
    }
}

fn build_swarm(keypair: identity::Keypair, topic_name: &str) -> Swarm<InteropBehaviour> {
    let local_peer_id = PeerId::from(keypair.public());

    let mut swarm = SwarmBuilder::with_existing_identity(keypair.clone())
        .with_tokio()
        .with_tcp(
            tcp::Config::default().nodelay(true),
            noise::Config::new,
            yamux::Config::default,
        )
        .expect("tcp transport")
        .with_quic()
        .with_behaviour(|key| {
            let identify = identify::Behaviour::new(
                identify::Config::new("/ipfs/id/1.0.0".to_string(), key.public())
                    .with_agent_version("rust-libp2p-interop/0.57.1".to_string())
                    .with_push_listen_addr_updates(false),
            );
            let ping = ping::Behaviour::new(
                ping::Config::new()
                    .with_interval(Duration::from_secs(2))
                    .with_timeout(Duration::from_secs(5)),
            );
            let gs_config = gossipsub::ConfigBuilder::default()
                .heartbeat_interval(Duration::from_millis(250))
                .validation_mode(ValidationMode::Permissive)
                .support_floodsub()
                .build()
                .expect("gossipsub config");
            let mut gossipsub =
                gossipsub::Behaviour::new(MessageAuthenticity::Signed(key.clone()), gs_config)
                    .expect("gossipsub behaviour");
            let topic = IdentTopic::new(topic_name);
            gossipsub.subscribe(&topic).expect("subscribe topic");

            let store = MemoryStore::new(local_peer_id);
            let mut kad = kad::Behaviour::new(local_peer_id, store);
            kad.set_mode(Some(Mode::Server));
            // Seed a known record so remote peers can verify GET_VALUE.
            let _ = kad.store_mut().put(Record {
                key: RecordKey::new(&b"clever-test-key"),
                value: b"rust-libp2p-value".to_vec(),
                publisher: Some(local_peer_id),
                expires: None,
            });

            InteropBehaviour {
                identify,
                ping,
                gossipsub,
                kad,
            }
        })
        .expect("behaviour")
        .with_swarm_config(|cfg| cfg.with_idle_connection_timeout(Duration::from_secs(60)))
        .build();

    swarm.behaviour_mut().kad.set_mode(Some(Mode::Server));
    swarm
}

fn flush_line(line: &str) {
    println!("{line}");
    let _ = std::io::stdout().flush();
}

pub struct ServeOpts {
    pub tcp_port: u16,
    pub quic_port: u16,
    pub topic: String,
    pub seed: Option<u64>,
    pub timeout_secs: u64,
    pub publish_on_sub: Option<String>,
    pub ready_file: Option<String>,
}

pub async fn run_serve(opts: ServeOpts) -> i32 {
    let keypair = make_keypair(opts.seed);
    let peer_id = PeerId::from(keypair.public());
    let mut swarm = build_swarm(keypair, &opts.topic);
    let topic = IdentTopic::new(&opts.topic);

    let tcp_addr: Multiaddr = format!("/ip4/127.0.0.1/tcp/{}", opts.tcp_port)
        .parse()
        .expect("tcp multiaddr");
    let quic_addr: Multiaddr = format!("/ip4/127.0.0.1/udp/{}/quic-v1", opts.quic_port)
        .parse()
        .expect("quic multiaddr");

    swarm.listen_on(tcp_addr).expect("listen tcp");
    swarm.listen_on(quic_addr).expect("listen quic");

    flush_line(&format!("PEER_ID {peer_id}"));

    let mut got_tcp: Option<Multiaddr> = None;
    let mut got_quic: Option<Multiaddr> = None;
    let mut announced_ready = false;

    let deadline = tokio::time::sleep(Duration::from_secs(opts.timeout_secs));
    tokio::pin!(deadline);

    loop {
        tokio::select! {
            _ = &mut deadline => {
                flush_line("SERVER_TIMEOUT");
                return 0;
            }
            ev = swarm.select_next_some() => {
                match ev {
                    SwarmEvent::NewListenAddr { address, .. } => {
                        let s = address.to_string();
                        if s.contains("/tcp/") && got_tcp.is_none() {
                            flush_line(&format!("LISTEN_TCP {s}"));
                            got_tcp = Some(address);
                        } else if s.contains("/quic-v1") && got_quic.is_none() {
                            flush_line(&format!("LISTEN_QUIC {s}"));
                            got_quic = Some(address);
                        }
                        if !announced_ready && got_tcp.is_some() && got_quic.is_some() {
                            announced_ready = true;
                            if let Some(ref rf) = opts.ready_file {
                                let content = format!(
                                    "PEER_ID {}\nLISTEN_TCP {}\nLISTEN_QUIC {}\n",
                                    peer_id,
                                    got_tcp.as_ref().unwrap(),
                                    got_quic.as_ref().unwrap()
                                );
                                let _ = std::fs::write(rf, content);
                            }
                            flush_line("READY");
                        }
                    }
                    SwarmEvent::ConnectionEstablished { peer_id, endpoint, .. } => {
                        flush_line(&format!("EVENT_CONNECTED {peer_id} {:?}", endpoint));
                    }
                    SwarmEvent::ConnectionClosed { peer_id, cause, .. } => {
                        flush_line(&format!("EVENT_DISCONNECTED {peer_id} {:?}", cause));
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Identify(ev)) => {
                        match ev {
                            identify::Event::Received { peer_id, info, .. } => {
                                for a in &info.listen_addrs {
                                    swarm.behaviour_mut().kad.add_address(&peer_id, a.clone());
                                }
                                flush_line(&format!(
                                    "EVENT_IDENTIFY_RECV {} agent={} proto={} protocols={}",
                                    peer_id,
                                    info.agent_version,
                                    info.protocol_version,
                                    info.protocols.len()
                                ));
                            }
                            identify::Event::Sent { peer_id, .. } => {
                                flush_line(&format!("EVENT_IDENTIFY_SENT {peer_id}"));
                            }
                            other => {
                                flush_line(&format!("EVENT_IDENTIFY_OTHER {:?}", other));
                            }
                        }
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Ping(ev)) => {
                        match ev.result {
                            Ok(rtt) => {
                                flush_line(&format!(
                                    "EVENT_PING_OK {} rtt_us={}",
                                    ev.peer,
                                    rtt.as_micros()
                                ));
                            }
                            Err(e) => {
                                flush_line(&format!("EVENT_PING_ERR {} {:?}", ev.peer, e));
                            }
                        }
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Gossipsub(ev)) => {
                        match ev {
                            gossipsub::Event::Subscribed { peer_id, topic: t } => {
                                flush_line(&format!("EVENT_GOSSIP_SUB {peer_id} topic={t}"));
                                if let Some(ref msg) = opts.publish_on_sub {
                                    let _ = swarm.behaviour_mut().gossipsub.publish(topic.clone(), msg.as_bytes());
                                    flush_line(&format!("EVENT_GOSSIP_PUBLISHED topic={} len={}", opts.topic, msg.len()));
                                }
                            }
                            gossipsub::Event::Message { propagation_source, message, .. } => {
                                let data_hex = hex::encode(&message.data);
                                flush_line(&format!(
                                    "EVENT_GOSSIP_MSG {} topic={} len={} data_hex={}",
                                    propagation_source,
                                    message.topic,
                                    message.data.len(),
                                    data_hex
                                ));
                                if message.data.starts_with(b"ping:") {
                                    let mut reply = b"pong:".to_vec();
                                    reply.extend_from_slice(&message.data[5..]);
                                    let _ = swarm.behaviour_mut().gossipsub.publish(topic.clone(), reply);
                                }
                            }
                            other => {
                                flush_line(&format!("EVENT_GOSSIP_OTHER {:?}", other));
                            }
                        }
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Kad(ev)) => {
                        match ev {
                            kad::Event::InboundRequest { request } => {
                                flush_line(&format!("EVENT_KAD_INBOUND {:?}", request));
                            }
                            kad::Event::RoutingUpdated { peer, .. } => {
                                flush_line(&format!("EVENT_KAD_ROUTABLE {peer}"));
                            }
                            other => {
                                flush_line(&format!("EVENT_KAD_OTHER {:?}", other));
                            }
                        }
                    }
                    _ => {}
                }
            }
        }
    }
}

pub struct DialOpts {
    pub addr: String,
    pub topic: String,
    pub seed: Option<u64>,
    pub timeout_secs: u64,
    pub publish: Option<String>,
    pub kad_find: bool,
    pub expect_identify: bool,
    pub expect_ping: bool,
    pub expect_gossip: bool,
}

pub async fn run_dial(opts: DialOpts) -> i32 {
    let keypair = make_keypair(opts.seed);
    let local_peer_id = PeerId::from(keypair.public());
    let mut swarm = build_swarm(keypair, &opts.topic);
    let topic = IdentTopic::new(&opts.topic);

    flush_line(&format!("PEER_ID {local_peer_id}"));
    let target: Multiaddr = opts.addr.parse().expect("valid multiaddr");
    swarm.dial(target.clone()).expect("dial");

    let mut connected_peer: Option<PeerId> = None;
    let mut got_identify = false;
    let mut got_ping = false;
    let mut got_gossip = false;
    let mut published = false;
    let mut kad_sent = false;
    let mut got_kad = !opts.kad_find;

    let deadline = tokio::time::sleep(Duration::from_secs(opts.timeout_secs));
    tokio::pin!(deadline);

    loop {
        let done = connected_peer.is_some()
            && (!opts.expect_identify || got_identify)
            && (!opts.expect_ping || got_ping)
            && (!opts.expect_gossip || got_gossip)
            && (opts.publish.is_none() || published)
            && got_kad;
        if done {
            flush_line("DIAL_INTEROP_PASS");
            return 0;
        }

        tokio::select! {
            _ = &mut deadline => {
                flush_line(&format!(
                    "DIAL_INTEROP_TIMEOUT connected={} identify={} ping={} gossip={} kad={}",
                    connected_peer.is_some(), got_identify, got_ping, got_gossip, got_kad
                ));
                return 1;
            }
            ev = swarm.select_next_some() => {
                match ev {
                    SwarmEvent::ConnectionEstablished { peer_id, endpoint, .. } => {
                        connected_peer = Some(peer_id);
                        flush_line(&format!("EVENT_CONNECTED {peer_id} {:?}", endpoint));
                        swarm.behaviour_mut().kad.add_address(&peer_id, target.clone());
                        if opts.kad_find && !kad_sent {
                            kad_sent = true;
                            swarm.behaviour_mut().kad.get_closest_peers(local_peer_id);
                        }
                    }
                    SwarmEvent::OutgoingConnectionError { error, .. } => {
                        flush_line(&format!("EVENT_DIAL_ERR {:?}", error));
                        return 2;
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Identify(ev)) => {
                        if let identify::Event::Received { peer_id, info, .. } = ev {
                            got_identify = true;
                            flush_line(&format!(
                                "EVENT_IDENTIFY_RECV {} agent={} proto={} protocols={}",
                                peer_id,
                                info.agent_version,
                                info.protocol_version,
                                info.protocols.len()
                            ));
                        }
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Ping(ev)) => {
                        match ev.result {
                            Ok(rtt) => {
                                got_ping = true;
                                flush_line(&format!("EVENT_PING_OK {} rtt_us={}", ev.peer, rtt.as_micros()));
                            }
                            Err(e) => {
                                flush_line(&format!("EVENT_PING_ERR {} {:?}", ev.peer, e));
                            }
                        }
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Gossipsub(ev)) => {
                        match ev {
                            gossipsub::Event::Subscribed { peer_id, topic: t } => {
                                flush_line(&format!("EVENT_GOSSIP_SUB {peer_id} topic={t}"));
                                if !published {
                                    if let Some(ref msg) = opts.publish {
                                        published = swarm.behaviour_mut().gossipsub.publish(topic.clone(), msg.as_bytes()).is_ok();
                                        flush_line(&format!("EVENT_GOSSIP_PUBLISHED topic={} len={}", opts.topic, msg.len()));
                                    }
                                }
                            }
                            gossipsub::Event::Message { propagation_source, message, .. } => {
                                got_gossip |= message.topic == topic.hash() && message.data == b"hello-from-clever-server";
                                flush_line(&format!(
                                    "EVENT_GOSSIP_MSG {} topic={} len={} data_hex={}",
                                    propagation_source,
                                    message.topic,
                                    message.data.len(),
                                    hex::encode(&message.data)
                                ));
                            }
                            _ => {}
                        }
                    }
                    SwarmEvent::Behaviour(InteropBehaviourEvent::Kad(ev)) => {
                        if let kad::Event::OutboundQueryProgressed { result: kad::QueryResult::GetClosestPeers(res), .. } = ev {
                            match res {
                                Ok(ok) => {
                                    got_kad |= !ok.peers.is_empty();
                                    flush_line(&format!("EVENT_KAD_CLOSEST peers={}", ok.peers.len()));
                                }
                                Err(e) => {
                                    flush_line(&format!("EVENT_KAD_ERR {:?}", e));
                                }
                            }
                        }
                    }
                    _ => {}
                }
            }
        }
    }
}
