//! The interop peer on russh's public API (tests/interop.sh).
//!
//!   russh_peer server PORT HOSTKEY AUTHKEY [KEX] [CIPHER]   serves one connection; echoes channel data
//!   russh_peer client PORT KEY HOSTKEY USER TOTAL REKEYS [KEX] [CIPHER]
//!        runs "echo", sends TOTAL bytes, checks that the same bytes come back
use std::borrow::Cow;
use std::sync::Arc;

use russh::keys::{load_secret_key, PrivateKey, PrivateKeyWithHashAlg, PublicKey, PublicKeyOrCertificate};
use russh::{client, server, Channel, ChannelId, ChannelMsg, Preferred};

fn preferred(args: &[String]) -> Preferred {
    let mut p = Preferred::default();
    if let Some(k) = args.first() {
        let name = russh::kex::Name::try_from(k.as_str()).expect("kex");
        p.kex = Cow::Owned(vec![name, russh::kex::EXTENSION_OPENSSH_STRICT_KEX_AS_CLIENT, russh::kex::EXTENSION_OPENSSH_STRICT_KEX_AS_SERVER]);
    }
    if let Some(c) = args.get(1) {
        p.cipher = Cow::Owned(vec![russh::cipher::Name::try_from(c.as_str()).expect("cipher")]);
    }
    p
}

struct Echo { auth: PublicKey, bytes: usize }
impl server::Handler for Echo {
    type Error = russh::Error;
    async fn auth_publickey(&mut self, _: &str, key: server::VerifiedPublicKey<'_>) -> Result<server::Auth, Self::Error> {
        Ok(if key.public_key.key_data() == self.auth.key_data() { server::Auth::Accept } else { server::Auth::reject() })
    }
    async fn channel_open_session(&mut self, _c: Channel<server::Msg>, reply: server::ChannelOpenHandle, _s: &mut server::Session) -> Result<(), Self::Error> {
        reply.accept().await;
        Ok(())
    }
    async fn exec_request(&mut self, c: ChannelId, _d: &[u8], s: &mut server::Session) -> Result<(), Self::Error> {
        s.channel_success(c)
    }
    async fn data(&mut self, c: ChannelId, d: &[u8], s: &mut server::Session) -> Result<(), Self::Error> {
        self.bytes += d.len();
        s.data(c, d.to_vec())
    }
    async fn channel_eof(&mut self, c: ChannelId, s: &mut server::Session) -> Result<(), Self::Error> {
        eprintln!("russh: server echoed {} bytes", self.bytes);
        s.exit_status_request(c, 0)?;
        s.eof(c)?;
        s.close(c)
    }
}

struct Cli { host: PublicKey }
impl client::Handler for Cli {
    type Error = russh::Error;
    async fn check_server_key(&mut self, k: &PublicKeyOrCertificate) -> Result<bool, Self::Error> {
        Ok(match k { PublicKeyOrCertificate::PublicKey { key, .. } => key.key_data() == self.host.key_data(), _ => false })
    }
}

#[tokio::main(flavor = "current_thread")]
async fn main() {
    let a: Vec<String> = std::env::args().collect();
    let port: u16 = a[2].parse().unwrap();
    if a[1] == "server" {
        let key: PrivateKey = load_secret_key(&a[3], None).unwrap();
        let auth = load_secret_key(&a[4], None).unwrap().public_key().clone();
        let config = Arc::new(server::Config { keys: vec![key], preferred: preferred(&a[5..]), nodelay: true, ..Default::default() });
        let l = tokio::net::TcpListener::bind(("127.0.0.1", port)).await.unwrap();
        let (sock, _) = l.accept().await.unwrap();
        let s = server::run_stream(config, sock, Echo { auth, bytes: 0 }).await.unwrap();
        if let Err(e) = s.await { eprintln!("russh: server ended: {e}"); }
        return;
    }
    let key = load_secret_key(&a[3], None).unwrap();
    let host = load_secret_key(&a[4], None).unwrap().public_key().clone();
    let total: usize = a[6].parse().unwrap();
    let rekeys: usize = a[7].parse().unwrap();
    let config = Arc::new(client::Config { preferred: preferred(&a[8..]), nodelay: true, ..Default::default() });
    let mut h = client::connect(config, ("127.0.0.1", port), Cli { host }).await.expect("connect");
    let ok = h.authenticate_publickey(a[5].as_str(), PrivateKeyWithHashAlg::new(Arc::new(key), None)).await.expect("auth");
    assert!(ok.success(), "authentication refused");
    let mut ch = h.channel_open_session().await.expect("channel");
    ch.exec(true, "echo").await.expect("exec");
    let data: Vec<u8> = (0..total).map(|i| ((i as u64).wrapping_mul(0x9E3779B97F4A7C15) >> 37) as u8).collect();
    let (mut sent, mut got, mut rk) = (0usize, Vec::new(), 0usize);
    while got.len() < total {
        if sent < total {
            let n = (1 + (sent * 7919) % 30000).min(total - sent);
            ch.data(&data[sent..sent + n]).await.expect("data");
            sent += n;
            if sent == total { ch.eof().await.expect("eof"); }
            if rk < rekeys && sent > total / (rekeys + 1) * (rk + 1) { h.rekey_soon().await.expect("rekey"); rk += 1; }
        }
        // drain what has come back, waiting only when everything has been sent
        loop {
            let m = if sent < total { match tokio::time::timeout(std::time::Duration::from_micros(200), ch.wait()).await { Ok(m) => m, Err(_) => break } }
                else { ch.wait().await };
            match m {
                Some(ChannelMsg::Data { data }) => got.extend_from_slice(&data),
                Some(ChannelMsg::Close) | None => { assert!(got.len() == total, "closed after {} of {} bytes", got.len(), total); break }
                _ => {}
            }
            if got.len() >= total { break }
        }
    }
    assert!(got == data, "the echoed bytes differ");
    eprintln!("russh: client echo of {} bytes equal, {} rekeys", got.len(), rk);
    let _ = h.disconnect(russh::Disconnect::ByApplication, "", "").await;
}
