// Added to a copy of russh 0.65.4's sources by build.sh (as `pub mod bench_shim`), which changes
// nothing else: it calls russh's own crate-private key exchange, cipher, negotiation and parsing
// code, the way its client and server sessions call it, so the benchmark times that code.

use std::sync::Arc;

use bytes::Bytes;
use ssh_encoding::{Decode, Encode, Reader};
use ssh_key::{PrivateKey, Signature};

use crate::cipher::{self, OpeningKey, SealingKey, CIPHERS};
use crate::helpers::{sign_with_hash_alg, EncodedExt};
use crate::keys::key::PrivateKeyWithHashAlg;
use crate::kex::{self, KexAlgorithm, KexAlgorithmImplementor, KexCause, KEXES};
use crate::mac;
use crate::negotiation::{Preferred, Select, Server};
use crate::session::Exchange;
use crate::sshbuffer::SSHBuffer;
use crate::{ChannelId, CryptoVec, Error};

pub struct Kx {
    name: kex::Name,
    key: PrivateKey,
    exchange: Exchange,
    host_blob: Vec<u8>,
}

pub struct ClientState(KexAlgorithm, Exchange);

impl Kx {
    pub fn new(alg: u32, seed: &[u8; 32], vc: &[u8], vs: &[u8], ic: &[u8], is: &[u8]) -> Kx {
        let pair = ssh_key::private::Ed25519Keypair::from_seed(seed);
        let key = PrivateKey::from(pair);
        let mut exchange = Exchange::new(vc, vs);
        exchange.client_kex_init = Bytes::copy_from_slice(ic);
        exchange.server_kex_init = Bytes::copy_from_slice(is);
        let host_blob = key.public_key().to_bytes().unwrap();
        Kx { name: if alg == 1 { kex::MLKEM768X25519_SHA256 } else { kex::CURVE25519 }, key, exchange, host_blob }
    }

    fn make(&self) -> KexAlgorithm {
        KEXES.get(&self.name).unwrap().make()
    }

    // client/kex.rs: client_dh. The client's exchange now holds its share; the wire payload.
    pub fn client_init(&self) -> Result<(ClientState, Vec<u8>), Error> {
        let mut kex = self.make();
        let mut ex = self.exchange.clone();
        let mut w = Vec::new();
        kex.client_dh(&mut ex.client_ephemeral, &mut w)?;
        Ok((ClientState(kex, ex), w))
    }

    // server/kex.rs: server_dh, the exchange hash, the signature, the reply, the keys.
    pub fn server_reply(&self, init: &[u8]) -> Result<(Vec<u8>, Vec<u8>), Error> {
        let mut kex = self.make();
        let mut ex = self.exchange.clone();
        let mut r = &init[1..];
        ex.client_ephemeral = Bytes::decode(&mut r)?.to_vec();
        kex.server_dh(&mut ex, init)?;
        let mut pubkey_vec = Vec::new();
        self.key.public_key().to_bytes()?.encode(&mut pubkey_vec)?;
        let mut buffer = CryptoVec::new();
        let hash = kex.compute_exchange_hash(&pubkey_vec, &ex, &mut buffer)?;
        let signature =
            sign_with_hash_alg(&PrivateKeyWithHashAlg::new(Arc::new(self.key.clone()), None), &hash)
                .map_err(|_| Error::Inconsistent)?;
        let mut w = Vec::new();
        crate::msg::KEX_ECDH_REPLY.encode(&mut w)?;
        self.key.public_key().to_bytes()?.encode(&mut w)?;
        ex.server_ephemeral.encode(&mut w)?;
        signature.encode(&mut w)?;
        let pair = kex.compute_keys(&hash, &hash, cipher::CHACHA20_POLY1305, mac::NONE, mac::NONE, true)?;
        std::hint::black_box(&pair);
        Ok((w, hash))
    }

    // client/kex.rs, WaitingForDhReply: the shared secret, the hash, the signature, the keys.
    pub fn client_finish(&self, st: ClientState, reply: &[u8]) -> Result<Vec<u8>, Error> {
        let ClientState(mut kex, mut ex) = st;
        let mut r = &reply[1..];
        let blob = Bytes::decode(&mut r)?;
        let key = crate::keys::key::parse_public_key(&blob)?;
        ex.server_ephemeral = Bytes::decode(&mut r)?.to_vec();
        kex.compute_shared_secret(&ex.server_ephemeral)?;
        let mut pubkey_vec = Vec::new();
        blob.encode(&mut pubkey_vec)?;
        let mut buffer = CryptoVec::new();
        let hash = kex.compute_exchange_hash(&pubkey_vec, &ex, &mut buffer)?;
        let sig = Bytes::decode(&mut r)?;
        let signature = Signature::decode(&mut &sig[..])?;
        signature::Verifier::verify(&key, hash.as_ref(), &signature).map_err(|_| Error::WrongServerSig)?;
        let pair = kex.compute_keys(&hash, &hash, cipher::CHACHA20_POLY1305, mac::NONE, mac::NONE, false)?;
        std::hint::black_box(&pair);
        Ok(hash)
    }

    pub fn host_blob(&self) -> &[u8] {
        &self.host_blob
    }
}

pub struct Ciph {
    seal: Box<dyn SealingKey + Send>,
    open: Box<dyn OpeningKey + Send>,
    sb: SSHBuffer,
    rb: SSHBuffer,
}

impl Ciph {
    pub fn new(gcm: bool, key: &[u8], iv: &[u8]) -> Ciph {
        let c = CIPHERS.get(if gcm { &cipher::AES_128_GCM } else { &cipher::CHACHA20_POLY1305 }).unwrap();
        Ciph {
            seal: c.make_sealing_key(&key[..c.key_len()], &iv[..c.nonce_len()], &[], &crate::mac::_NONE),
            open: c.make_opening_key(&key[..c.key_len()], &iv[..c.nonce_len()], &[], &crate::mac::_NONE),
            sb: SSHBuffer::new(),
            rb: SSHBuffer::new(),
        }
    }

    // SealingKey::write: framing, padding, encryption, into russh's own buffer
    pub fn seal(&mut self, payload: &[u8]) -> &[u8] {
        self.sb.buffer.clear();
        self.seal.write(payload, &mut self.sb);
        &self.sb.buffer
    }

    // cipher::read without the socket: the length, then the packet opened in russh's buffer; the payload
    pub fn open(&mut self, packet: &[u8]) -> Result<&[u8], Error> {
        let b = &mut self.rb;
        let seqn = b.seqn.0;
        b.buffer.clear();
        b.buffer.extend_from_slice(&packet[..4]);
        let len = self.open.decrypt_packet_length(seqn, &packet[..4]);
        let len = u32::from_be_bytes(len) as usize;
        if len + self.open.tag_len() + 4 != packet.len() {
            return Err(Error::PacketSize(len));
        }
        b.buffer.resize(packet.len(), 0);
        b.buffer[4..].copy_from_slice(&packet[4..]);
        let plaintext = self.open.open(seqn, &mut b.buffer)?;
        let padding = *plaintext.first().unwrap_or(&0) as usize;
        let end = plaintext.len().checked_sub(padding).ok_or(Error::IndexOutOfBounds)?;
        b.seqn += std::num::Wrapping(1);
        Ok(&b.buffer[5..end + 4])
    }

    pub fn reset(&mut self) {
        self.sb.seqn.0 = 0;
        self.rb.seqn.0 = 0;
    }
}

// Select::read_kex on a server: the whole KEXINIT parsed and negotiated
pub fn kexinit(buffer: &[u8], pref: &Preferred) -> Result<u32, Error> {
    let names = Server::read_kex(buffer, pref, None, None, &KexCause::Initial)?;
    Ok(names.strict_kex() as u32)
}

// server/encrypted.rs, CHANNEL_DATA: the decoding alone
pub fn channel_data(mut r: &[u8]) -> Result<(u32, usize), Error> {
    let r = &mut r;
    u8::decode(r)?;
    let ch = ChannelId::decode(r)?;
    let data = Bytes::decode(r)?;
    r.ensure_finished()?;
    let data = std::hint::black_box(data);
    Ok((u32::from(ch), data.len()))
}

pub fn unused(e: &Signature) -> Vec<u8> {
    e.encoded().unwrap_or_default()
}
