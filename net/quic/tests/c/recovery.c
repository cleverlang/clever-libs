// Recovery against RFC 9002 and RFC 9438 written out again in floating point and plain C: the
// probe timer in its modes, persistent congestion, ECN, discarded spaces, and CUBIC's window.
// (RTT, loss and NewReno are also compared with quiche: tests/c/interop.c.)
#include "util.h"
#include <math.h>
#define CAP 1024
#define NW (448 + 3 * CAP)
#define MS 1000000ull
static uint64_t st[NW], ack[CAP], lost[CAP], res[4];
enum { SRTT = 3, VAR = 4, PTO = 8, CWND = 10, FL = 11, SSTH = 12, WMAX = 17, K_ = 20, EVENTS = 50, PERS = 51 };
static void init(int cc, int server, uint64_t mad) { CHECK(quic_rec_init(st, NW, CAP, 1200, cc, mad, server) == 0); }
static uint64_t sent(int s, uint64_t pn, uint64_t n, uint64_t fl, uint64_t now) { return quic_rec_sent(st, NW, s, pn, n, fl, now); }
static uint64_t acks(int s, uint64_t lo, uint64_t hi, uint64_t delay, uint64_t ce, uint64_t now) { uint64_t r[2] = {lo, hi}; return quic_rec_ack(st, NW, s, r, 2, 0, 1, delay, ce, now, ack, CAP, lost, CAP, res); }
static uint64_t timer(uint64_t now) { return quic_rec_timer(st, NW, now); }
static uint64_t base(void) { uint64_t v = 4 * st[VAR]; return st[SRTT] + (v > MS ? v : MS); }

int main(void) {
  uint64_t t = 1000 * MS;
  // a client's Initial flight, no sample: PTO 333 + max(4 * 166.5, 1) ms, then doubled
  init(0, 0, 25 * MS);
  CHECK(st[CWND] == 12000);                                     // 10 datagrams
  CHECK(timer(t) == t + 999 * MS);                              // anti-deadlock: nothing in flight, not validated
  CHECK(sent(0, 0, 1200, 3, t) == 0);
  CHECK(timer(t) == t + 999 * MS);
  quic_rec_timeout(st, NW, t + 999 * MS, lost, CAP, res); CHECK(res[0] == 2 && res[2] == 0 && st[PTO] == 1);
  CHECK(timer(t) == t + 2 * 999 * MS);
  CHECK(sent(0, 1, 1200, 3, t + 999 * MS) == 0);
  CHECK(timer(t) == t + 999 * MS + 1998 * MS);
  // its acknowledgment: first sample 40 ms, ack delay ignored; still not validated, so the
  // count stays and the Handshake timer runs from now
  CHECK(acks(0, 1, 1, 30 * MS, 0, t + 1039 * MS) == 0 && res[0] == 1 && res[2] == 1);
  CHECK(st[SRTT] == 40 * MS && st[VAR] == 20 * MS && st[PTO] == 1);
  CHECK(res[1] == 1 && lost[0] == 0);                            // the first is lost by time
  CHECK(acks(0, 0, 0, 0, 0, t + 1040 * MS) == 0 && res[0] == 0); // and its late ACK changes nothing
  CHECK(timer(t + 1040 * MS) == t + 1040 * MS + 2 * base());
  quic_rec_flags(st, NW, 4, 0);
  quic_rec_timeout(st, NW, t + 1300 * MS, lost, CAP, res); CHECK(res[0] == 2 && res[2] == 1);
  CHECK(sent(1, 0, 600, 3, t + 1300 * MS) == 0);
  CHECK(acks(1, 0, 0, 0, 0, t + 1340 * MS) == 0 && st[PTO] == 0);            // a Handshake ACK validates
  CHECK(timer(t + 1340 * MS) == 0);
  // application data: no PTO before the handshake is confirmed; then with max_ack_delay
  CHECK(sent(2, 0, 1000, 3, t + 1400 * MS) == 0);
  CHECK(timer(t + 1400 * MS) == 0);
  quic_rec_flags(st, NW, 2, 0);
  CHECK(timer(t + 1400 * MS) == t + 1400 * MS + base() + 25 * MS);
  quic_rec_timeout(st, NW, t + 1500 * MS, lost, CAP, res); CHECK(res[0] == 2 && res[2] == 2);
  CHECK(timer(t + 1500 * MS) == t + 1400 * MS + 2 * (base() + 25 * MS));
  // the amplification limit silences the server's timer
  quic_rec_flags(st, NW, 16, 0); CHECK(timer(t + 1500 * MS) == 0); quic_rec_flags(st, NW, 0, 16);
  // ACK-only packets are tracked, not in flight
  uint64_t f = st[FL]; CHECK(sent(2, 1, 50, 0, t + 1510 * MS) == 0 && st[FL] == f);
  // discarding a space takes its packets out of flight
  init(0, 1, 0);
  for (int i = 0; i < 4; i++) sent(0, i, 1200, 3, t + i);
  for (int i = 0; i < 2; i++) sent(1, i, 900, 3, t + i);
  CHECK(st[FL] == 6600); CHECK(quic_rec_discard(st, NW, 0) == 0 && st[FL] == 1800); CHECK(quic_rec_discard(st, NW, 2) == E_ARG);
  // the peer may not acknowledge what was not sent
  CHECK(acks(1, 0, 2, 0, 0, t + 50 * MS) == E_PROTOCOL); CHECK(acks(0, 0, 9, 0, 0, t) == E_PROTOCOL);
  // Reject malformed public ACK ranges atomically, even below the tracked floor.
  init(0, 1, 0);
  CHECK(sent(2, 0, 1200, 3, t) == 0 && sent(2, 1024, 1200, 3, t+1) == 0);
  uint64_t invalid[][4] = {{1024,1024,1024,1024}, {1024,1024,1,0}, {0,0,1,1}};
  for (int i = 0; i < 3; i++) {
    uint64_t before[NW];
    memcpy(before, st, sizeof st);
    CHECK(quic_rec_ack(st, NW, 2, invalid[i], 4, 0, 2, 0, 0, t+2, ack, CAP, lost, CAP, res) == E_ARG);
    CHECK(!memcmp(before, st, sizeof st));
  }
  CHECK(acks(2, 1023, 1023, 0, 0, t+3) == 0 && !res[0] && res[1] == 1 && lost[0] == 0);
  CHECK(st[FL] == 1200 && !res[2]);
  // the packet threshold, the time threshold and its timer
  init(0, 1, 0); quic_rec_flags(st, NW, 2, 0);
  for (int i = 0; i < 6; i++) sent(2, i, 1200, 3, t + i * MS);
  CHECK(acks(2, 5, 5, 0, 0, t + 45 * MS) == 0 && res[1] == 3 && lost[0] == 0 && lost[1] == 1 && lost[2] == 2);
  CHECK(st[EVENTS] == 1 && st[CWND] == 6000 && st[FL] == 2400);
  uint64_t d = 40 * MS + 5 * MS;                                 // 9/8 of 40 ms
  CHECK(timer(t + 45 * MS) == t + 3 * MS + d);
  CHECK(quic_rec_timeout(st, NW, t + 3 * MS + d, lost, CAP, res) == 0 && res[0] == 1 && res[1] == 1 && lost[0] == 3);
  CHECK(timer(t + 50 * MS) == t + 4 * MS + d); CHECK(st[EVENTS] == 1);       // the same recovery period
  // ECN: a higher CE count is a congestion event, the same count is not
  init(0, 1, 0); quic_rec_flags(st, NW, 2, 0);
  for (int i = 0; i < 8; i++) sent(2, i, 1200, 3, t + i);
  acks(2, 0, 0, 0, 1, t + 10 * MS); CHECK(st[EVENTS] == 1 && st[CWND] == 6000);
  acks(2, 1, 1, 0, 1, t + 11 * MS); CHECK(st[EVENTS] == 1);
  acks(2, 2, 2, 0, 2, t + 12 * MS); CHECK(st[EVENTS] == 1);      // sent before recovery began
  sent(2, 8, 1200, 3, t + 13 * MS); acks(2, 8, 8, 0, 3, t + 30 * MS); CHECK(st[EVENTS] == 2 && st[CWND] == 3000);
  // persistent congestion: every packet over more than 3 (PTO + max_ack_delay) lost
  for (int w = 0; w < 2; w++) {
    init(0, 1, 10 * MS); quic_rec_flags(st, NW, 2, 0);
    sent(2, 0, 1200, 3, t); acks(2, 0, 0, 0, 0, t + 20 * MS);
    uint64_t pc = 3 * (50 * MS + 10 * MS), n = 1;               // srtt 20 ms, rttvar 7.5 ms after the second sample
    for (int i = 0; i < 6; i++) sent(2, n++, 1200, 3, t + 30 * MS + pc * i / 5 + (i == 5 ? w * 1000 : 0));
    uint64_t late = t + 30 * MS + pc + 500 * MS;
    sent(2, n, 1200, 3, late); acks(2, n, n, 0, 0, late + 20 * MS);
    CHECK(res[1] == 6); CHECK(st[PERS] == (uint64_t)w); CHECK(st[CWND] == (w ? 2400 + 1200 : 6600));      // the ACK then grows the minimum window
  }
  // an acknowledged packet in between breaks the period
  init(0, 1, 10 * MS); quic_rec_flags(st, NW, 2, 0);
  sent(2, 0, 1200, 3, t); acks(2, 0, 0, 0, 0, t + 20 * MS);
  for (int i = 1; i <= 6; i++) sent(2, i, 1200, 3, t + 30 * MS + (uint64_t)(i - 1) * 40 * MS);
  acks(2, 3, 3, 0, 0, t + 130 * MS); CHECK(res[1] == 2);
  sent(2, 7, 1200, 3, t + 700 * MS); acks(2, 7, 7, 0, 0, t + 720 * MS); CHECK(res[1] == 3 && st[PERS] == 0);
  // CUBIC: grow in slow start, lose, then follow W_cubic(t) = 0.4 (t - K)^3 + W_max
  long n = 0; double worst = 0;
  for (int tr = 0; tr < 40; tr++) {
    init(1, 1, 0); quic_rec_flags(st, NW, 2, 0);
    uint64_t now = t, pn = 0, rtt = (20 + below(100)) * MS; int grow = 2 + (int)below(5);
    uint64_t t0 = 0; double wmax = 0, k = 0, cw0 = 0; int first = 1;
    for (int r = 0; r < grow + 60; r++) {
      uint64_t w = st[CWND] / 1200, lo = pn;
      if (w > 900) w = 900;
      for (uint64_t i = 0; i < w; i++) sent(2, pn++, 1200, 3, now);
      now += rtt;
      if (r == grow) {                                           // lose the first packet
        uint64_t before = st[CWND];
        CHECK(acks(2, lo + 1, pn - 1, 0, 0, now) == 0 && res[1] == 1);
        wmax = (double)before; CHECK(st[CWND] == before * 7 / 10 && st[SSTH] == st[CWND]); CHECK(st[WMAX] == before);
        cw0 = (double)st[CWND];
        now++;                                                   // sent after recovery began
        continue;
      }
      uint64_t c0 = st[CWND];
      CHECK(acks(2, lo, pn - 1, 0, 0, now) == 0 && res[1] == 0);
      if (r < grow) CHECK(st[CWND] == c0 + w * 1200);            // slow start
      if (r > grow && w < 900) {
        if (first) {
          first = 0; t0 = now; k = cbrt((wmax - cw0) / 1200 / 0.4);
          CHECK(fabs((double)st[K_] - 1000 * k) <= 2);
        }
        // the target a round trip ahead, or the Reno-friendly window if that is larger
        double x = (double)(now - t0) / 1e9, wc = 0.4 * pow(x - k, 3) * 1200 + wmax, wr = cw0 + 1200 * (9.0 / 17) * ((double)(now - t0) / (double)rtt);
        double want = wc > wr ? wc : wr;
        if (x > 0 && wc > wr && want > cw0 && want < 1.2 * wmax) {
          double e = fabs((double)st[CWND] - want) / want;
          if (e > worst) worst = e;
          n++; CHECK(e < 0.12);
        }
      }
    }
  }
  printf("   CUBIC: %ld windows within %.1f%% of W_cubic(t)\n", n, 100 * worst);
  return done("recovery");
}
