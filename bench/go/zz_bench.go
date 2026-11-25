package device

// Added (by bench/go/build.sh, to a verbatim copy of golang.zx2c4.com/wireguard) so that the
// benchmark reaches the package's unexported parts: the loops below call wireguard-go's own
// functions in the order its routines do. Every iteration checks its result.

import (
	"bytes"
	"encoding/binary"
	"net"
	"net/netip"
	"time"

	"golang.org/x/crypto/blake2s"
	"golang.org/x/crypto/chacha20poly1305"
	"golang.zx2c4.com/wireguard/conn"
	"golang.zx2c4.com/wireguard/replay"
	"golang.zx2c4.com/wireguard/tun/tuntest"
)

type BenchPair struct {
	da, db *Device
	ab, ba *Peer // da's peer (b), db's peer (a)
}

func must(ok bool, what string) {
	if !ok {
		panic("wireguard-go: " + what)
	}
}

func NewBenchPair() *BenchPair {
	mk := func() *Device {
		sk, err := newPrivateKey()
		must(err == nil, "key")
		d := NewDevice(tuntest.NewChannelTUN().TUN(), conn.NewDefaultBind(), NewLogger(LogLevelSilent, ""))
		d.SetPrivateKey(sk)
		return d
	}
	p := &BenchPair{da: mk(), db: mk()}
	var err error
	p.ab, err = p.da.NewPeer(p.db.staticIdentity.publicKey)
	must(err == nil, "peer")
	p.ba, err = p.db.NewPeer(p.da.staticIdentity.publicKey)
	must(err == nil, "peer")
	p.ab.Start()
	p.ba.Start()
	p.db.allowedips.Insert(netip.MustParsePrefix("10.0.0.0/24"), p.ba)
	return p
}

func (p *BenchPair) Close() { p.da.Close(); p.db.Close() }

// the parts of one handshake; times[0..3] get the durations (initiator create, responder
// consume + create, initiator consume + keepalive). Between handshakes the responder's flood
// timer and timestamp are reset: wireguard-go's timestamps advance in 16 ms steps and it
// accepts one initiation per 20 ms, which would refuse a tight loop.
func (p *BenchPair) Handshake(times *[3]time.Duration) {
	p.ba.handshake.lastTimestamp = [12]byte{}
	p.ba.handshake.lastInitiationConsumption = time.Time{}

	t0 := time.Now()
	mi, err := p.da.CreateMessageInitiation(p.ab)
	must(err == nil, "create initiation")
	pi := make([]byte, MessageInitiationSize)
	must(mi.marshal(pi) == nil, "marshal")
	p.ab.cookieGenerator.AddMacs(pi)

	t1 := time.Now()
	must(p.db.cookieChecker.CheckMAC1(pi), "mac1")
	var ri MessageInitiation
	must(ri.unmarshal(pi) == nil, "unmarshal")
	peer := p.db.ConsumeMessageInitiation(&ri)
	must(peer == p.ba, "consume initiation")
	mr, err := p.db.CreateMessageResponse(peer)
	must(err == nil, "create response")
	pr := make([]byte, MessageResponseSize)
	must(mr.marshal(pr) == nil, "marshal")
	peer.cookieGenerator.AddMacs(pr)
	must(peer.BeginSymmetricSession() == nil, "session")

	t2 := time.Now()
	must(p.da.cookieChecker.CheckMAC1(pr), "mac1")
	var rr MessageResponse
	must(rr.unmarshal(pr) == nil, "unmarshal")
	must(p.da.ConsumeMessageResponse(&rr) == p.ab, "consume response")
	must(p.ab.BeginSymmetricSession() == nil, "session")
	kp := p.ab.keypairs.Current()
	out := sealTo(kp, make([]byte, MaxMessageSizeBench), nil, 0)
	t3 := time.Now()
	times[0] += t1.Sub(t0)
	times[1] += t2.Sub(t1)
	times[2] += t3.Sub(t2)

	n := p.open(out)
	must(n == 0, "keepalive")
}

const MaxMessageSizeBench = 66000

// RoutineEncryption's body for one packet; payload is copied in first (its caller read it
// from the TUN device into this buffer)
func sealTo(kp *Keypair, buffer []byte, payload []byte, mtu int) []byte {
	var paddingZeros [PaddingMultiple]byte
	var nonce [chacha20poly1305.NonceSize]byte
	copy(buffer[MessageTransportHeaderSize:], payload)
	packet := buffer[MessageTransportHeaderSize : MessageTransportHeaderSize+len(payload)]
	n := kp.sendNonce.Add(1) - 1
	header := buffer[:MessageTransportHeaderSize]
	binary.LittleEndian.PutUint32(header[0:4], MessageTransportType)
	binary.LittleEndian.PutUint32(header[4:8], kp.remoteIndex)
	binary.LittleEndian.PutUint64(header[8:16], n)
	paddingSize := calculatePaddingSize(len(packet), mtu)
	packet = append(packet, paddingZeros[:paddingSize]...)
	binary.LittleEndian.PutUint64(nonce[4:], n)
	return kp.send.Seal(header, nonce[:], packet, nil)
}

// RoutineReceiveIncoming's checks, RoutineDecryption's and RoutineSequentialReceiver's bodies
// for one packet (in place), without queues, timers and the TUN write
func (p *BenchPair) open(buf []byte) int {
	must(binary.LittleEndian.Uint32(buf[:4]) == MessageTransportType && len(buf) >= MessageTransportSize, "type")
	value := p.db.indexTable.Lookup(binary.LittleEndian.Uint32(buf[MessageTransportOffsetReceiver:MessageTransportOffsetCounter]))
	kp := value.keypair
	must(kp != nil && !kp.created.Add(RejectAfterTime).Before(time.Now()), "keypair")
	var nonce [chacha20poly1305.NonceSize]byte
	content := buf[MessageTransportOffsetContent:]
	counter := binary.LittleEndian.Uint64(buf[MessageTransportOffsetCounter:MessageTransportOffsetContent])
	binary.LittleEndian.PutUint64(nonce[4:], counter)
	pt, err := kp.receive.Open(content[:0], nonce[:], content, nil)
	must(err == nil, "open")
	must(kp.replayFilter.ValidateCounter(counter, RejectAfterMessages), "replay")
	p.ba.ReceivedWithKeypair(kp)
	if len(pt) == 0 {
		return 0
	}
	must(pt[0]>>4 == 4 && len(pt) >= 20, "ip")
	length := int(binary.BigEndian.Uint16(pt[IPv4offsetTotalLength : IPv4offsetTotalLength+2]))
	must(length <= len(pt) && length >= 20, "ip length")
	src := pt[IPv4offsetSrc : IPv4offsetSrc+net.IPv4len]
	must(p.db.allowedips.Lookup(src) == p.ba, "allowed ip")
	return length
}

func ipPacket(n int) []byte {
	p := make([]byte, n)
	for i := range p {
		p[i] = byte(i*7 + 3)
	}
	p[0] = 0x45
	p[2] = byte(n >> 8)
	p[3] = byte(n)
	copy(p[12:], []byte{10, 0, 0, 1})
	copy(p[16:], []byte{10, 0, 0, 2})
	return p
}

func BenchHandshake(n int, stage int) int64 {
	p := NewBenchPair()
	defer p.Close()
	var t [3]time.Duration
	for i := 0; i < n; i++ {
		p.Handshake(&t)
	}
	switch stage {
	case 0:
		return int64(t[0] + t[1] + t[2])
	default:
		return int64(t[stage-1])
	}
}

func BenchTransport(size, n, what int) int64 {
	p := NewBenchPair()
	defer p.Close()
	var t [3]time.Duration
	p.Handshake(&t)
	kp := p.ab.keypairs.Current()
	mtu := size
	if mtu < 1420 {
		mtu = 1420
	}
	pt := ipPacket(size)
	buf := make([]byte, size+64)
	o := sealTo(kp, buf, pt, mtu)
	must(len(o) == size+32 && p.open(o) == size && bytes.Equal(o[16:16+size], pt), "round trip")
	switch what {
	case 0:
		t0 := time.Now()
		for i := 0; i < n; i++ {
			o := sealTo(kp, buf, pt, mtu)
			must(len(o) == size+32, "length")
		}
		return int64(time.Since(t0))
	case 1:
		batch := 64
		if n < batch {
			batch = n
		}
		store := make([][]byte, batch)
		back := make([]byte, batch*(size+64))
		var ns time.Duration
		done := 0
		for done < n {
			for j := range store {
				store[j] = sealTo(kp, back[j*(size+64):(j+1)*(size+64)], pt, mtu)
			}
			t0 := time.Now()
			for j := range store {
				must(p.open(store[j]) == size, "open")
			}
			ns += time.Since(t0)
			must(bytes.Equal(store[0][16:16+size], pt), "plaintext")
			done += batch
		}
		return int64(float64(ns) * float64(n) / float64(done))
	default:
		t0 := time.Now()
		for i := 0; i < n; i++ {
			o := sealTo(kp, buf, pt, mtu)
			must(p.open(o) == size, "open")
		}
		return int64(time.Since(t0))
	}
}

func ReplayVerdicts(c []uint64, out []byte) {
	var f replay.Filter
	for i, x := range c {
		out[i] = 0
		if f.ValidateCounter(x, RejectAfterMessages) {
			out[i] = 1
		}
	}
}

func BenchReplay(c []uint64, reps int) int64 {
	var acc int64
	for r := 0; r < reps; r++ {
		var f replay.Filter
		for _, x := range c {
			if f.ValidateCounter(x, RejectAfterMessages) {
				acc++
			}
		}
	}
	return acc
}

func BenchMac(n, what int) int64 {
	p := NewBenchPair()
	defer p.Close()
	mi, err := p.da.CreateMessageInitiation(p.ab)
	must(err == nil, "create")
	pi := make([]byte, MessageInitiationSize)
	must(mi.marshal(pi) == nil, "marshal")
	p.ab.cookieGenerator.AddMacs(pi)
	src := []byte{192, 0, 2, 7, 1, 2}
	switch what {
	case 0:
		t := time.Now()
		for i := 0; i < n; i++ {
			must(p.db.cookieChecker.CheckMAC1(pi), "mac1")
		}
		return int64(time.Since(t))
	case 1:
		t := time.Now()
		for i := 0; i < n; i++ {
			must(p.db.cookieChecker.CheckMAC1(pi), "mac1")
			must(!p.db.cookieChecker.CheckMAC2(pi, src), "mac2")
			r, err := p.db.cookieChecker.CreateReply(pi, mi.Sender, src)
			must(err == nil, "reply")
			b := make([]byte, MessageCookieReplySize)
			must(r.marshal(b) == nil, "marshal")
		}
		return int64(time.Since(t))
	case 2, 3:
		r, err := p.db.cookieChecker.CreateReply(pi, mi.Sender, src)
		must(err == nil, "reply")
		must(p.ab.cookieGenerator.ConsumeReply(r), "consume")
		if what == 3 {
			b := make([]byte, MessageCookieReplySize)
			must(r.marshal(b) == nil, "marshal")
			t := time.Now()
			for i := 0; i < n; i++ {
				var rr MessageCookieReply
				must(rr.unmarshal(b) == nil, "unmarshal")
				must(p.ab.cookieGenerator.ConsumeReply(&rr), "consume")
			}
			return int64(time.Since(t))
		}
		p.ab.cookieGenerator.AddMacs(pi)
		t := time.Now()
		for i := 0; i < n; i++ {
			must(p.db.cookieChecker.CheckMAC1(pi) && p.db.cookieChecker.CheckMAC2(pi, src), "mac2")
		}
		return int64(time.Since(t))
	default:
		var key [32]byte
		for i := range key {
			key[i] = 9
		}
		var acc byte
		t := time.Now()
		for i := 0; i < n; i++ {
			var m [16]byte
			mac, _ := blake2s.New128(key[:])
			mac.Write(pi[:116])
			mac.Sum(m[:0])
			acc |= m[0]
		}
		d := int64(time.Since(t))
		_ = acc
		return d
	}
}
