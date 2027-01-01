/* The length limits of clever-kdf through the C ABI (docs/DESIGN.md, "Refusals" and
 * "Tests"): the lengths that no real buffer reaches (2^61 bytes, 2^37 bytes), which
 * tests/refusals/main.clvr cannot pass.
 *
 * Every pointer handed to an export points into a page mapped PROT_NONE, so any byte an
 * export touches, to read or to write, faults. Two kinds of case:
 *
 *   refuse  one length is the first one over its limit (or far over it, where a sum of
 *           lengths could wrap). The export must return false and touch nothing: no fault.
 *   reach   one length is the largest the limit allows. The export must go on to use the
 *           memory, so it must fault: it returned false or true without touching a byte,
 *           and the limit is too low (or the check is wrong).
 *
 * All other lengths are 0 (an output length 32), so that the one length under test is the
 * only reason to refuse. The limits (docs/DESIGN.md, "Refusals"):
 *
 *   key, salt, prk, password   2^61 - 1       (SHA256_MSG_MAX)
 *   msg, ikm                   2^61 - 65      (HMAC_SHA256_MSG_MAX)
 *   info                       2^61 - 98      (HKDF_SHA256_INFO_MAX)
 *   hkdf out                   8160           (255 * 32)
 *   pbkdf2 salt                2^61 - 69      (PBKDF2_SHA256_SALT_MAX)
 *   pbkdf2 out                 137438953440   ((2^32 - 1) * 32)
 *
 * Needs the C that `tools/dist.sh DIR` writes (tests/run.sh step 3 builds it):
 *
 *   cc -std=c11 -O1 -Wall -Werror -I DIR -o limits limits.c DIR/clever_kdf.c
 *
 * Prints `FAIL limits <case> <what happened>` per wrong case and a last line
 * `P passed, F failed`. It exits 1 if any case is wrong.
 */
#define _DEFAULT_SOURCE 1

#include <setjmp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "clever_kdf.h"

#define P61 ((uint64_t)1 << 61)
#define MAX_PARAMS 4

/* out of hmac_sha256, tag of hmac_sha256_verify and prk of hkdf_sha256_extract have no length */
_Static_assert(CLEVER_KDF_SHA256_LEN == 32, "the headers give the size of the fixed buffers");

enum fn { F_HMAC, F_VERIFY, F_EXTRACT, F_EXPAND, F_HKDF, F_PBKDF2, F_COUNT };

/* what one call did */
enum outcome { O_FALSE, O_TRUE, O_FAULT, O_TRAP, O_TIMEOUT };

static const char *const outcome_text[] = {
    "returned false", "returned true", "faulted (touched memory)", "trapped", "ran too long"};

/* one length parameter of an export: its name, its largest accepted value, the stem of its
 * case names (<stem>Max is the first value over the limit, as in docs/DESIGN.md,
 * "Tests"; <stem>AtLimit, <stem>Wild<k>), and the value the other cases give it (an output
 * length is 32, anything else 0) */
struct param {
  const char *name;
  uint64_t max;
  const char *stem;
  uint64_t neutral;
};

struct export_fn {
  const char *name;
  int nparams;
  struct param params[MAX_PARAMS];
};

static const struct export_fn exports[F_COUNT] = {
    [F_HMAC] = {"hmac_sha256", 2,
                {{"key_len", P61 - 1, "hmacKey", 0}, {"msg_len", P61 - 65, "hmacMsg", 0}}},
    [F_VERIFY] = {"hmac_sha256_verify", 2,
                  {{"key_len", P61 - 1, "verifyKey", 0},
                   {"msg_len", P61 - 65, "verifyMsg", 0}}},
    [F_EXTRACT] = {"hkdf_sha256_extract", 2,
                   {{"salt_len", P61 - 1, "extractSalt", 0},
                    {"ikm_len", P61 - 65, "extractIkm", 0}}},
    [F_EXPAND] = {"hkdf_sha256_expand", 3,
                  {{"out_len", 8160, "hkdfLen", 32},
                   {"prk_len", P61 - 1, "hkdfPrk", 0},
                   {"info_len", P61 - 98, "hkdfInfo", 0}}},
    [F_HKDF] = {"hkdf_sha256", 4,
                {{"out_len", 8160, "hkdfLen", 32},
                 {"salt_len", P61 - 1, "hkdfSalt", 0},
                 {"ikm_len", P61 - 65, "hkdfIkm", 0},
                 {"info_len", P61 - 98, "hkdfInfo", 0}}},
    [F_PBKDF2] = {"pbkdf2_sha256", 3,
                  {{"out_len", 137438953440ull, "pbkdf2Len", 32},
                   {"password_len", P61 - 1, "pbkdf2Password", 0},
                   {"salt_len", P61 - 69, "pbkdf2Salt", 0}}},
};

static uint8_t *guard; /* a page, PROT_NONE: every access faults */
static sigjmp_buf env;
static volatile sig_atomic_t last_signal;

static void on_signal(int sig) {
  last_signal = sig;
  siglongjmp(env, 1);
}

/* One call of an export with every pointer in the guard page and the given lengths. */
static bool call(enum fn f, const uint64_t *l) {
  const uint8_t *p = guard;
  switch (f) {
  case F_HMAC:
    return hmac_sha256(guard, p, l[0], p, l[1]);
  case F_VERIFY:
    return hmac_sha256_verify(p, l[0], p, l[1], p);
  case F_EXTRACT:
    return hkdf_sha256_extract(guard, p, l[0], p, l[1]);
  case F_EXPAND:
    return hkdf_sha256_expand(guard, l[0], p, l[1], p, l[2]);
  case F_HKDF:
    return hkdf_sha256(guard, l[0], p, l[1], p, l[2], p, l[3]);
  case F_PBKDF2:
    return pbkdf2_sha256(guard, l[0], p, l[1], p, l[2], 1u);
  default:
    return false;
  }
}

/* What the call did: it returned (O_FALSE, O_TRUE), or a signal ended it. */
static enum outcome attempt(enum fn f, const uint64_t *l) {
  volatile int result = O_FALSE;
  if (sigsetjmp(env, 1) == 0) {
    alarm(30);
    result = call(f, l) ? O_TRUE : O_FALSE;
    alarm(0);
  } else {
    alarm(0);
    switch (last_signal) {
    case SIGSEGV:
    case SIGBUS:
      result = O_FAULT;
      break;
    case SIGALRM:
      result = O_TIMEOUT;
      break;
    default:
      result = O_TRAP;
      break;
    }
  }
  return (enum outcome)result;
}

static int cases;
static int wrong;

static void expect(const char *name, enum fn f, int param, uint64_t value, enum outcome want) {
  uint64_t l[MAX_PARAMS];
  const struct export_fn *e = &exports[f];
  for (int i = 0; i < e->nparams; i++) {
    l[i] = e->params[i].neutral;
  }
  l[param] = value;
  enum outcome got = attempt(f, l);
  cases++;
  if (got != want) {
    wrong++;
    printf("FAIL limits %s %s %s=%llu: %s, want %s\n", name, e->name, e->params[param].name,
           (unsigned long long)value, outcome_text[got], outcome_text[want]);
  }
}

/* The harness itself: a read and a write of the guard page fault, and a call that does not
 * touch it returns. If these fail, every case below means nothing. */
static void harness(void) {
  for (int w = 0; w < 2; w++) {
    volatile int result = O_FALSE;
    if (sigsetjmp(env, 1) == 0) {
      if (w == 0) {
        result = ((volatile uint8_t *)guard)[0] != 0 ? O_TRUE : O_FALSE;
      } else {
        ((volatile uint8_t *)guard)[0] = 1;
        result = O_TRUE;
      }
    } else {
      result = last_signal == SIGSEGV || last_signal == SIGBUS ? O_FAULT : O_TRAP;
    }
    cases++;
    if (result != O_FAULT) {
      wrong++;
      printf("FAIL limits harness %s of the PROT_NONE page %s\n", w == 0 ? "read" : "write",
             outcome_text[result]);
    }
  }
}

int main(void) {
  long page = sysconf(_SC_PAGESIZE);
  void *m = mmap(NULL, (size_t)page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (m == MAP_FAILED) {
    printf("FAIL limits harness mmap failed\n");
    return 1;
  }
  guard = m;

  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = on_signal;
  sigemptyset(&sa.sa_mask);
  int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGABRT, SIGALRM};
  for (size_t i = 0; i < sizeof sigs / sizeof sigs[0]; i++) {
    sigaction(sigs[i], &sa, NULL);
  }

  harness();

  /* the values far over a limit: where a sum of two lengths could wrap, and the largest */
  const uint64_t wild[] = {(uint64_t)1 << 62, (uint64_t)1 << 63, UINT64_MAX - 63, UINT64_MAX};
  char name[96];
  for (int f = 0; f < F_COUNT; f++) {
    const struct export_fn *e = &exports[f];
    for (int i = 0; i < e->nparams; i++) {
      const struct param *p = &e->params[i];
      /* the first value over the limit refuses (the case of the DESIGN's table) */
      snprintf(name, sizeof name, "%sMax", p->stem);
      expect(name, (enum fn)f, i, p->max + 1, O_FALSE);
      /* the limit itself is accepted: the export goes on to touch memory */
      snprintf(name, sizeof name, "%sAtLimit", p->stem);
      expect(name, (enum fn)f, i, p->max, O_FAULT);
      for (size_t k = 0; k < sizeof wild / sizeof wild[0]; k++) {
        snprintf(name, sizeof name, "%sWild%zu", p->stem, k);
        expect(name, (enum fn)f, i, wild[k], O_FALSE);
      }
    }
  }

  printf("%d passed, %d failed\n", cases - wrong, wrong);
  return wrong != 0;
}
