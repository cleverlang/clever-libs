// Compiles the clever-pq C amalgamation into this package with the system C compiler.
//
// Default: <repo>/dist/clever_pq.c. Override (e.g. to test against an unreleased build):
//   CGO_CFLAGS="'-DCLEVER_PQ_C=\"/abs/path/to/source.c\"'" go test ./...
// or simply: make test CLEVER_PQ_C=/path/to/source.c
#ifdef CLEVER_PQ_C
#include CLEVER_PQ_C
#else
#include "../../dist/clever_pq.c"
#endif
