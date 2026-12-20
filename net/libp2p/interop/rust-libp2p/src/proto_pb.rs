//! Exact prost wire schemas matching rust-libp2p 0.57.1 generated protobufs:
//! - libp2p-noise 0.47.0 (payload.proto.rs)
//! - libp2p-kad 0.49.0 (dht.pb.rs)
//! - libp2p-gossipsub 0.50.1 (gossipsub.pb.rs)

pub mod noise_pb {
    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct NoiseExtensions {
        #[prost(bytes = "vec", repeated, tag = "1")]
        pub webtransport_certhashes: Vec<Vec<u8>>,
        #[prost(string, repeated, tag = "2")]
        pub stream_muxers: Vec<String>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct NoiseHandshakePayload {
        #[prost(bytes = "vec", tag = "1")]
        pub identity_key: Vec<u8>,
        #[prost(bytes = "vec", tag = "2")]
        pub identity_sig: Vec<u8>,
        #[prost(message, optional, tag = "4")]
        pub extensions: Option<NoiseExtensions>,
    }
}

pub mod dht_pb {
    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct Record {
        #[prost(bytes = "vec", tag = "1")]
        pub key: Vec<u8>,
        #[prost(bytes = "vec", tag = "2")]
        pub value: Vec<u8>,
        #[prost(string, tag = "5")]
        pub time_received: String,
        #[prost(bytes = "vec", tag = "666")]
        pub publisher: Vec<u8>,
        #[prost(uint32, tag = "777")]
        pub ttl: u32,
    }

    #[derive(Clone, PartialEq, ::prost::Message)]
    pub struct Message {
        #[prost(enumeration = "MessageType", tag = "1")]
        pub r#type: i32,
        #[prost(int32, tag = "10")]
        pub cluster_level_raw: i32,
        #[prost(bytes = "vec", tag = "2")]
        pub key: Vec<u8>,
        #[prost(message, optional, tag = "3")]
        pub record: Option<Record>,
        #[prost(message, repeated, tag = "8")]
        pub closer_peers: Vec<Peer>,
        #[prost(message, repeated, tag = "9")]
        pub provider_peers: Vec<Peer>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct Peer {
        #[prost(bytes = "vec", tag = "1")]
        pub id: Vec<u8>,
        #[prost(bytes = "vec", repeated, tag = "2")]
        pub addrs: Vec<Vec<u8>>,
        #[prost(enumeration = "ConnectionType", tag = "3")]
        pub connection: i32,
    }

    #[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, PartialOrd, Ord, ::prost::Enumeration)]
    #[repr(i32)]
    pub enum MessageType {
        PutValue = 0,
        GetValue = 1,
        AddProvider = 2,
        GetProviders = 3,
        FindNode = 4,
        Ping = 5,
    }

    #[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, PartialOrd, Ord, ::prost::Enumeration)]
    #[repr(i32)]
    pub enum ConnectionType {
        NotConnected = 0,
        Connected = 1,
        CanConnect = 2,
        CannotConnect = 3,
    }
}

pub mod gossipsub_pb {
    #[derive(Clone, PartialEq, ::prost::Message)]
    pub struct Rpc {
        #[prost(message, repeated, tag = "1")]
        pub subscriptions: Vec<SubOpts>,
        #[prost(message, repeated, tag = "2")]
        pub publish: Vec<Message>,
        #[prost(message, optional, tag = "3")]
        pub control: Option<ControlMessage>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct SubOpts {
        #[prost(bool, optional, tag = "1")]
        pub subscribe: Option<bool>,
        #[prost(string, optional, tag = "2")]
        pub topic_id: Option<String>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct Message {
        #[prost(bytes = "vec", optional, tag = "1")]
        pub from: Option<Vec<u8>>,
        #[prost(bytes = "vec", optional, tag = "2")]
        pub data: Option<Vec<u8>>,
        #[prost(bytes = "vec", optional, tag = "3")]
        pub seqno: Option<Vec<u8>>,
        #[prost(string, required, tag = "4")]
        pub topic: String,
        #[prost(bytes = "vec", optional, tag = "5")]
        pub signature: Option<Vec<u8>>,
        #[prost(bytes = "vec", optional, tag = "6")]
        pub key: Option<Vec<u8>>,
    }

    #[derive(Clone, PartialEq, ::prost::Message)]
    pub struct ControlMessage {
        #[prost(message, repeated, tag = "1")]
        pub ihave: Vec<ControlIHave>,
        #[prost(message, repeated, tag = "2")]
        pub iwant: Vec<ControlIWant>,
        #[prost(message, repeated, tag = "3")]
        pub graft: Vec<ControlGraft>,
        #[prost(message, repeated, tag = "4")]
        pub prune: Vec<ControlPrune>,
        #[prost(message, repeated, tag = "5")]
        pub idontwant: Vec<ControlIDontWant>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct ControlIHave {
        #[prost(string, optional, tag = "1")]
        pub topic_id: Option<String>,
        #[prost(bytes = "vec", repeated, tag = "2")]
        pub message_ids: Vec<Vec<u8>>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct ControlIWant {
        #[prost(bytes = "vec", repeated, tag = "1")]
        pub message_ids: Vec<Vec<u8>>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct ControlGraft {
        #[prost(string, optional, tag = "1")]
        pub topic_id: Option<String>,
    }

    #[derive(Clone, PartialEq, ::prost::Message)]
    pub struct ControlPrune {
        #[prost(string, optional, tag = "1")]
        pub topic_id: Option<String>,
        #[prost(message, repeated, tag = "2")]
        pub peers: Vec<PeerInfo>,
        #[prost(uint64, optional, tag = "3")]
        pub backoff: Option<u64>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct ControlIDontWant {
        #[prost(bytes = "vec", repeated, tag = "1")]
        pub message_ids: Vec<Vec<u8>>,
    }

    #[derive(Clone, PartialEq, Eq, Hash, ::prost::Message)]
    pub struct PeerInfo {
        #[prost(bytes = "vec", optional, tag = "1")]
        pub peer_id: Option<Vec<u8>>,
        #[prost(bytes = "vec", optional, tag = "2")]
        pub signed_peer_record: Option<Vec<u8>>,
    }
}
