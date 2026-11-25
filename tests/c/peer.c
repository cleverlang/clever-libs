/* The interop peer (tests/interop.sh): a small SSH client and server on the engine.
 *
 *   peer client PORT KEYFILE USER HOSTPKFILE COMMAND       runs COMMAND, prints its output
 *   peer echo   PORT KEYFILE USER HOSTPKFILE COMMAND TOTAL REKEYS
 *        runs COMMAND (which echoes its input), sends TOTAL random bytes and checks every
 *        byte that comes back; asks for REKEYS key re-exchanges on the way
 *   peer server PORT HOSTKEYFILE AUTHKEYFILE CONNECTIONS
 *        accepts the one key; "echo" echoes, anything else prints `clever-ssh: COMMAND`
 *
 * Key files are read by the engine (ssh_keyfile_parse). Loopback only. The last line on stderr
 * says what was negotiated. */
#include "conn.h"
#include <sys/wait.h>

static const char *KEXN[] = { "?", "mlkem768x25519-sha256", "curve25519-sha256", "curve25519-sha256@libssh.org" };
static const char *CIPN[] = { "none", "chacha20-poly1305@openssh.com", "aes128-gcm@openssh.com" };
static conn C;

static void die_(const char *what, uint64_t e) {
  fprintf(stderr, "peer: %s: error %llu\n", what, (unsigned long long)(e >= SSH_ERR ? e - SSH_ERR : e)); exit(1);
}
static void readkey(const char *path, uint8_t seed[32], uint8_t pk[32]) {
  static uint8_t t[8192]; FILE *f = fopen(path, "rb");
  if (!f) { perror(path); exit(2); }
  size_t n = fread(t, 1, sizeof t, f); fclose(f);
  uint64_t e = ssh_keyfile_parse(seed, pk, t, n);
  if (e) die_("ssh_keyfile_parse", e);
}
static void report(conn *c, const char *role) {
  uint64_t v[8]; ssh_info(c->s.st, v);
  fprintf(stderr, "peer: %s kex %s c2s %s s2c %s, %d sealed, %d opened\n", role, KEXN[v[0] & 3], CIPN[v[1] % 3], CIPN[v[2] % 3], c->sealed, c->opened);
}
static size_t lp(uint8_t *o, const void *s, size_t n) { pbe32(o, n); memcpy(o + 4, s, n); return 4 + n; }

/* ---- client ---- */
static int client(int echo, int argc, char **argv) {
  int port = atoi(argv[2]);
  uint8_t seed[32], pk[32], hseed[32], hpk[32];
  readkey(argv[3], seed, pk);
  const char *user = argv[4], *cmd = argv[6];
  readkey(argv[5], hseed, hpk);
  size_t total = echo ? strtoull(argv[7], 0, 10) : 0; int rekeys = echo ? atoi(argv[8]) : 0, rekeyed = 0;
  conn *c = &C;
  c_start(c, tcp_connect("127.0.0.1", port), 0);
  uint64_t e = ssh_pin_host_key(c->s.st, c->s.pb, hpk);
  if (e) die_("pin", e);
  if ((e = c_pump(c))) die_("kexinit", e);
  int stage = 0, status = -1, got_eof = 0;
  uint64_t chan = 0, ev[8], sent = 0, got = 0;
  uint8_t *data = malloc(total + 1); rndbuf(data, total);
  static uint8_t m[PKT_MAX];
  while (!c->eof && !got_eof) {
    if (stage == 0 && ssh_open(c->s.st)) {
      m[0] = 5; size_t n = 1 + lp(m + 1, "ssh-userauth", 12);
      if ((e = c_send(c, m, n))) die_("service", e);
      stage = 1;
    }
    /* send data while the peer's window lasts */
    while (stage == 5 && sent < total && ssh_open(c->s.st)) {
      size_t k = 1 + rnd() % 40000; if (k > total - sent) k = total - sent;
      uint64_t n = ssh_channel_data(c->s.st, m, 200000, chan, data + sent, k, ev);
      if (n == ERR(E_WINDOW)) break;
      if (is_err(n)) die_("channel_data", n);
      if ((e = c_send(c, m, n))) die_("send", e);
      sent += ev[0];
      if (rekeyed < rekeys && sent > total / (rekeys + 1) * (rekeyed + 1)) { ssh_rekey(c->s.st); rekeyed++; if ((e = c_pump(c))) die_("rekey", e); break; }
      if (c->out_n > 4000000) break;
    }
    if (stage == 5 && sent == total && ssh_open(c->s.st)) {
      uint64_t n = ssh_channel_signal(c->s.st, m, sizeof m, chan, 96);
      if (is_err(n) || (e = c_send(c, m, n))) die_("eof", e);
      stage = 6;
    }
    c_io(c, 5000);
    for (;;) {
      uint64_t n = c_next(c);
      if (n == 0) break;
      if (n == ERR(E_DISCONNECT)) { got_eof = 1; break; }
      if (is_err(n)) die_("recv", n);
      if ((e = c_pump(c))) die_("next", e);
      uint8_t t = c->pay[0];
      if (t == 6 && stage == 1) {
        n = ssh_auth_request(c->s.st, c->s.pb, m, sizeof m, seed, (const uint8_t *)user, strlen(user));
        if (is_err(n) || (e = c_send(c, m, n))) die_("auth", e);
        stage = 2;
      } else if (t == 51) die_("authentication refused", 51);
      else if (t == 52 && stage == 2) {
        n = ssh_channel_open(c->s.st, m, sizeof m, (const uint8_t *)"session", 7, 2000000, 32768, ev);
        if (is_err(n) || (e = c_send(c, m, n))) die_("open", e);
        chan = ev[0]; stage = 3;
      } else if (t >= 90 && t <= 100) {
        uint64_t r = ssh_channel_in(c->s.st, c->s.ks, c->pay, n, ev);
        if (r) die_("channel_in", r);
        if (ev[0] == 91 && stage == 3) {
          uint8_t b[600]; size_t bn = lp(b, cmd, strlen(cmd));
          n = ssh_channel_request(c->s.st, m, sizeof m, chan, (const uint8_t *)"exec", 4, true, b, bn);
          if (is_err(n) || (e = c_send(c, m, n))) die_("exec", e);
          stage = 4;
        } else if (ev[0] == 99 && stage == 4) stage = echo ? 5 : 6;
        else if (ev[0] == 94) {
          if (echo) {
            if (got + ev[3] > total || memcmp(data + got, c->pay + ev[2], ev[3])) die_("echoed bytes differ", got);
            got += ev[3];
          } else fwrite(c->pay + ev[2], 1, ev[3], stdout);
          if (ssh_open(c->s.st)) {
            n = ssh_channel_adjust(c->s.st, m, sizeof m, chan, ev[3]);
            if (is_err(n) || (e = c_send(c, m, n))) die_("adjust", e);
          }
        } else if (ev[0] == 98 && ev[6] == 11 && !memcmp(c->pay + ev[5], "exit-status", 11)) status = be32(c->pay + ev[2]);
        else if (ev[0] == 97) { n = ssh_channel_signal(c->s.st, m, sizeof m, chan, 97); if (!is_err(n)) c_send(c, m, n); got_eof = 1; }
      }
    }
  }
  m[0] = 1; pbe32(m + 1, 11); pbe32(m + 5, 0); pbe32(m + 9, 0); c_send(c, m, 13); c_flush(c);
  report(c, "client");
  if (echo) {
    if (got != total) die_("not all bytes came back", got);
    fprintf(stderr, "peer: echo of %zu bytes equal, %d rekeys\n", total, rekeyed);
  }
  return echo ? 0 : (status == 0 ? 0 : 1);
}

/* ---- server ---- */
static int serve(int fd, uint8_t hseed[32], uint8_t auth[32]) {
  conn *c = &C;
  c_start(c, fd, 1);
  uint64_t e, ev[8];
  if ((e = ssh_set_host_key(c->s.st, c->s.pb, c->s.ks, hseed))) die_("host key", e);
  if ((e = c_pump(c))) die_("kexinit", e);
  static uint8_t m[PKT_MAX], q[8 << 20]; size_t qn = 0; uint64_t chan = 99;
  int echo = 0, eof = 0, done = 0, bytes = 0;
  while (!c->eof && !done) {
    while (qn && ssh_open(c->s.st) && chan != 99) {
      uint64_t n = ssh_channel_data(c->s.st, m, 200000, chan, q, qn, ev);
      if (is_err(n)) { if (n == ERR(E_WINDOW)) break; die_("channel_data", n); }
      if ((e = c_send(c, m, n))) die_("send", e);
      memmove(q, q + ev[0], qn - ev[0]); qn -= ev[0];
      n = ssh_channel_adjust(c->s.st, m, sizeof m, chan, ev[0]);
      if (echo && !is_err(n)) c_send(c, m, n);
    }
    if (eof && !qn && ssh_open(c->s.st)) {
      uint8_t z[4] = { 0 };
      uint64_t n = ssh_channel_request(c->s.st, m, sizeof m, chan, (const uint8_t *)"exit-status", 11, false, z, 4);
      if (!is_err(n)) c_send(c, m, n);
      n = ssh_channel_signal(c->s.st, m, sizeof m, chan, 96); if (!is_err(n)) c_send(c, m, n);
      n = ssh_channel_signal(c->s.st, m, sizeof m, chan, 97); if (!is_err(n)) c_send(c, m, n);
      eof = 0;
    }
    c_io(c, 5000);
    for (;;) {
      uint64_t n = c_next(c);
      if (n == 0) break;
      if (n == ERR(E_DISCONNECT)) { done = 1; break; }
      if (is_err(n)) die_("recv", n);
      if ((e = c_pump(c))) die_("next", e);
      uint8_t t = c->pay[0];
      if (t == 5) { m[0] = 6; size_t k = 1 + lp(m + 1, "ssh-userauth", 12); if ((e = c_send(c, m, k))) die_("accept", e); }
      else if (t == 50) {
        uint8_t pk[32];
        uint64_t r = ssh_auth_check(c->s.st, c->s.pb, c->pay, n, pk, ev);
        int known = !memcmp(pk, auth, 32);
        if (r == 0 && ev[0] == 1 && known) { n = ssh_auth_accept(c->s.st, m, sizeof m); c_send(c, m, n); }
        else if (r == 0 && ev[0] == 2 && known) {          /* PK_OK */
          m[0] = 60; size_t k = 1 + lp(m + 1, "ssh-ed25519", 11);
          uint8_t b[51]; pbe32(b, 11); memcpy(b + 4, "ssh-ed25519", 11); pbe32(b + 15, 32); memcpy(b + 19, pk, 32);
          k += lp(m + k, b, 51); c_send(c, m, k);
        } else { m[0] = 51; size_t k = 1 + lp(m + 1, "publickey", 9); m[k++] = 0; c_send(c, m, k); }
      } else if (t == 80) {                                /* GLOBAL_REQUEST */
        uint32_t k = be32(c->pay + 1); if (5 + k < n && c->pay[5 + k]) { m[0] = 82; c_send(c, m, 1); }
      } else if (t >= 90 && t <= 100) {
        uint64_t r = ssh_channel_in(c->s.st, c->s.ks, c->pay, n, ev);
        if (r) die_("channel_in", r);
        if (ev[0] == 90) {
          if (ev[1] == 16 || ev[3] != 7 || memcmp(c->pay + ev[2], "session", 7)) n = ssh_channel_refuse(c->s.st, m, sizeof m, ev[1], 3);
          else { chan = ev[1]; n = ssh_channel_accept(c->s.st, m, sizeof m, chan, 2000000, 32768); }
          if (is_err(n) || (e = c_send(c, m, n))) die_("open answer", e);
        } else if (ev[0] == 98) {
          int ok = ev[6] == 4 && !memcmp(c->pay + ev[5], "exec", 4), env = ev[6] == 3;
          if (ok) {
            uint32_t k = be32(c->pay + ev[2]); if (k + 4 > ev[3]) die_("exec request", 0);
            echo = k == 4 && !memcmp(c->pay + ev[2] + 4, "echo", 4);
            if (!echo) { qn = snprintf((char *)q, 2000, "clever-ssh: %.*s\n", (int)k, c->pay + ev[2] + 4); eof = 1; }
          }
          if (ev[4]) { n = ssh_channel_signal(c->s.st, m, sizeof m, chan, ok || env ? 99 : 100); c_send(c, m, n); }
        } else if (ev[0] == 94) {
          if (qn + ev[3] > sizeof q) die_("queue", 0);
          memcpy(q + qn, c->pay + ev[2], ev[3]); qn += ev[3]; bytes += ev[3];
        } else if (ev[0] == 96) eof = 1;
        else if (ev[0] == 97) {}
      }
    }
  }
  report(c, "server");
  if (echo) fprintf(stderr, "peer: echoed %d bytes\n", bytes);
  close(fd); free(c->out);
  return 0;
}

int main(int argc, char **argv) {
  rng_s ^= (uint64_t)getpid() * 0x1000193ull;
  if (argc >= 7 && !strcmp(argv[1], "client")) return client(0, argc, argv);
  if (argc >= 9 && !strcmp(argv[1], "echo")) return client(1, argc, argv);
  if (argc >= 6 && !strcmp(argv[1], "server")) {
    uint8_t hs[32], hp[32], as[32], ap[32];
    readkey(argv[3], hs, hp); readkey(argv[4], as, ap);
    int l = tcp_listen(atoi(argv[2]));
    int bad = 0;                                           /* one process per connection */
    for (int i = 0; i < atoi(argv[5]); i++) {
      int fd = accept(l, 0, 0), st = 0; pid_t k = fork();
      if (k == 0) { close(l); rng_s ^= (uint64_t)getpid() * 0x1000193ull; exit(serve(fd, hs, ap)); }
      close(fd); waitpid(k, &st, 0); bad |= st;
    }
    return bad != 0;
  }
  fprintf(stderr, "usage: see the head of peer.c\n"); return 2;
}
