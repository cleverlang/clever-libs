// Framed stdin/stdout peer for tests/c/sessions.c. A zero-length flight passes the turn.
use rustls::pki_types::{CertificateDer, PrivateKeyDer};
use rustls::server::WebPkiClientVerifier;
use rustls::{
    ClientConfig, ClientConnection, Connection, HandshakeKind, RootCertStore, ServerConfig,
    ServerConnection,
};
use std::io::{self, Read, Write};
use std::sync::Arc;

#[allow(dead_code)]
#[path = "../common.rs"]
mod common;

fn cert(name: &str) -> CertificateDer<'static> {
    std::fs::read(format!("tests/certs/{name}.der"))
        .unwrap()
        .into()
}

fn key() -> PrivateKeyDer<'static> {
    PrivateKeyDer::Pkcs8(std::fs::read("tests/certs/ed25519.key.der").unwrap().into())
}

fn send(conn: &mut Connection) {
    let mut buf = Vec::new();
    while conn.wants_write() {
        conn.write_tls(&mut buf).unwrap();
    }
    let mut out = io::stdout().lock();
    out.write_all(&(buf.len() as u32).to_be_bytes()).unwrap();
    out.write_all(&buf).unwrap();
    out.flush().unwrap();
}

fn run(mut conn: Connection, resumed: bool) {
    for _ in 0..16 {
        send(&mut conn);
        let mut size = [0; 4];
        io::stdin().read_exact(&mut size).unwrap();
        let n = u32::from_be_bytes(size) as usize;
        assert!(n > 0 && n <= 40960);
        let mut frame = vec![0; n];
        io::stdin().read_exact(&mut frame).unwrap();
        let mut bytes = frame.as_slice();
        while !bytes.is_empty() {
            assert!(conn.read_tls(&mut bytes).unwrap() > 0);
            if conn
                .process_new_packets()
                .unwrap()
                .plaintext_bytes_to_read()
                > 0
            {
                assert_eq!(
                    conn.handshake_kind() == Some(HandshakeKind::Resumed),
                    resumed
                );
                let mut msg = [0; 4];
                conn.reader().read_exact(&mut msg).unwrap();
                assert_eq!(&msg, b"ping");
                conn.writer().write_all(b"pong").unwrap();
                send(&mut conn);
                return;
            }
        }
    }
    panic!("incomplete handshake");
}

fn main() {
    let args: Vec<_> = std::env::args().collect();
    let auth = args[2] == "auth";
    let group = common::group_by_name(&args[3]).unwrap();
    let provider = common::provider(&[group]);
    let mut roots = RootCertStore::empty();
    roots.add(cert("ca")).unwrap();
    let versions = &[&rustls::version::TLS13];
    if args[1] == "server" {
        let builder = ServerConfig::builder_with_provider(provider.clone())
            .with_protocol_versions(versions)
            .unwrap();
        let builder = if auth {
            let verifier = WebPkiClientVerifier::builder_with_provider(Arc::new(roots), provider)
                .build()
                .unwrap();
            builder.with_client_cert_verifier(verifier)
        } else {
            builder.with_no_client_auth()
        };
        let mut cfg = builder
            .with_single_cert(vec![cert("ed25519")], key())
            .unwrap();
        cfg.send_tls13_tickets = if auth { 0 } else { 1 };
        let cfg = Arc::new(cfg);
        for i in 0..if auth { 1 } else { 2 } {
            run(ServerConnection::new(cfg.clone()).unwrap().into(), i == 1);
        }
    } else {
        let builder = ClientConfig::builder_with_provider(provider)
            .with_protocol_versions(versions)
            .unwrap()
            .with_root_certificates(roots);
        let cfg = if auth {
            builder
                .with_client_auth_cert(vec![cert("client-ed25519")], key())
                .unwrap()
        } else {
            builder.with_no_client_auth()
        };
        let cfg = Arc::new(cfg);
        for i in 0..if auth { 1 } else { 2 } {
            run(
                ClientConnection::new(cfg.clone(), "localhost".try_into().unwrap())
                    .unwrap()
                    .into(),
                i == 1,
            );
        }
    }
}
