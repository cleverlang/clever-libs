#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#include "../../../../dist/clever_pq.c"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "../../../../bindings/c/clever_pq_signer.c"
