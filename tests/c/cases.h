/* Reading the case files tests/limbo/convert.py (and the fuzzers) write. */
#ifndef CASES_H
#define CASES_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    char id[512];
    const uint8_t *chain; uint32_t chain_len;
    const uint8_t *anchors; uint32_t anchors_len;
    char host[256]; uint32_t host_len;
    uint64_t time;
    uint8_t purpose, expected, skip;
} xcase;

typedef struct { uint8_t *buf; size_t len, at; } xfile;

static int xfile_open(xfile *f, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) { perror(path); return 0; }
    fseek(fp, 0, SEEK_END); f->len = (size_t)ftell(fp); fseek(fp, 0, SEEK_SET);
    f->buf = malloc(f->len + 1); f->at = 0;
    if (fread(f->buf, 1, f->len, fp) != f->len) { fclose(fp); return 0; }
    fclose(fp);
    return 1;
}

static int xget(xfile *f, const uint8_t **p, uint32_t *n) {
    if (f->len - f->at < 4) return 0;
    memcpy(n, f->buf + f->at, 4); f->at += 4;
    if (f->len - f->at < *n) return 0;
    *p = f->buf + f->at; f->at += *n;
    return 1;
}

/* the next case, 0 at the end */
static int xnext(xfile *f, xcase *c) {
    const uint8_t *p; uint32_t n;
    if (f->at >= f->len) return 0;
    if (!xget(f, &p, &n)) return 0;
    if (n >= sizeof c->id) n = sizeof c->id - 1;
    memcpy(c->id, p, n); c->id[n] = 0;
    if (!xget(f, &c->chain, &c->chain_len) || !xget(f, &c->anchors, &c->anchors_len)) return 0;
    if (!xget(f, &p, &n)) return 0;
    if (n >= sizeof c->host) n = sizeof c->host - 1;
    memcpy(c->host, p, n); c->host[n] = 0; c->host_len = n;
    if (f->len - f->at < 11) return 0;
    memcpy(&c->time, f->buf + f->at, 8);
    c->purpose = f->buf[f->at + 8]; c->expected = f->buf[f->at + 9]; c->skip = f->buf[f->at + 10];
    f->at += 11;
    if (c->time == 0) c->time = (uint64_t)time(NULL);
    return 1;
}
#endif
