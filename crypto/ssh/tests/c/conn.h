/* A socket host for the engine: non-blocking, one poll loop, an output queue. */
#pragma once
#include "util.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
  int fd;
  sess s;
  uint8_t in[2 * PKT_MAX]; size_t in_n;
  uint8_t *out; size_t out_n, out_off, out_cap;
  uint8_t pay[PKT_MAX];
  size_t need;
  int is_server, eof;
  int sealed, opened;
} conn;

static void c_queue(conn *c, const uint8_t *p, size_t n) {
  if (c->out_n + n > c->out_cap) { c->out_cap = (c->out_n + n) * 2; c->out = realloc(c->out, c->out_cap); }
  memcpy(c->out + c->out_n, p, n); c->out_n += n;
}
static void c_flush(conn *c) {
  while (c->out_off < c->out_n) {
    ssize_t k = write(c->fd, c->out + c->out_off, c->out_n - c->out_off);
    if (k < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (k <= 0) { c->eof = 1; return; }
    c->out_off += k;
  }
  c->out_n = c->out_off = 0;
}
/* everything the key exchange wants to send */
static uint64_t c_pump(conn *c) {
  static uint8_t b[4096];
  for (;;) {
    uint64_t n = s_next(&c->s, b, sizeof b);
    if (n == 0) return 0;
    if (is_err(n)) return n;
    c_queue(c, b, n);
  }
}
static uint64_t c_send(conn *c, const uint8_t *m, size_t n) {
  static uint8_t b[PKT_MAX + 64];
  uint64_t k = s_seal(&c->s, b, sizeof b, m, n);
  if (is_err(k)) return k;
  c_queue(c, b, k); c->sealed++;
  return 0;
}
static void c_start(conn *c, int fd, int server) {
  memset(c, 0, sizeof *c);
  c->fd = fd; c->is_server = server;
  int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  ssh_session_init(c->s.st, c->s.pb, c->s.ks, server);
  uint8_t v[256]; uint64_t n = ssh_version_write(c->s.st, v, sizeof v);
  c_queue(c, v, n);
}
/* waits up to ms; reads what there is */
static void c_io(conn *c, int ms) {
  c_flush(c);
  struct pollfd p = { c->fd, (short)(POLLIN | (c->out_n ? POLLOUT : 0)), 0 };
  poll(&p, 1, ms);
  if (p.revents & POLLOUT) c_flush(c);
  if (p.revents & (POLLIN | POLLHUP | POLLERR)) {
    if (c->in_n < sizeof c->in) {
      ssize_t k = read(c->fd, c->in + c->in_n, sizeof c->in - c->in_n);
      if (k == 0 || (k < 0 && errno != EAGAIN && errno != EINTR)) c->eof = 1;
      if (k > 0) c->in_n += k;
    }
  }
}
static void c_drop(conn *c, size_t n) { memmove(c->in, c->in + n, c->in_n - n); c->in_n -= n; }
/* the next payload in c->pay: its length, 0 when more bytes are needed, or an error */
static uint64_t c_next(conn *c) {
  while (!ssh_version_done(c->s.st)) {
    uint64_t k = ssh_version_read(c->s.st, c->s.pb, c->s.ks, c->in, c->in_n);
    if (is_err(k) || k == 0) return k;
    c_drop(c, k);
  }
  if (!c->need) {
    if (c->in_n < 4) return 0;
    uint64_t t = s_len(&c->s, c->in);
    if (is_err(t)) return t;
    c->need = t;
  }
  if (c->in_n < c->need) return 0;
  uint64_t n = s_recv(&c->s, c->pay, sizeof c->pay, c->in, c->need);
  c_drop(c, c->need); c->need = 0;
  if (!is_err(n)) c->opened++;
  return n;
}
static int tcp_connect(const char *host, int port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
  inet_pton(AF_INET, host, &a.sin_addr);
  for (int i = 0; i < 100; i++) {
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) return fd;
    close(fd); usleep(50000); fd = socket(AF_INET, SOCK_STREAM, 0);
  }
  perror("connect"); exit(2);
}
static int tcp_listen(int port) {          /* 127.0.0.1 only */
  int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 8)) { perror("listen"); exit(2); }
  return fd;
}
