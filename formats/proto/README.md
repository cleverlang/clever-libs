# clever-proto

A Protocol Buffers (proto3) wire codec, a zero-copy message decoder and encoder, and the `.proto`
compiler that generates them, written in [Clever](../cleverlang). It compiles to one C file with
a plain C ABI and to a WebAssembly module with no imports.

- **Total on untrusted input.** All 30 exports are `@noabort(strict)`, proven on every build: no
  trap site, no allocation, no host call. `out/dist/clever_proto.c` has no `__builtin_trap`,
  `clv_trap` or `abort`; `out/dist/clever_proto.wasm` no import and no `unreachable`. No `unsafe`.
- **Strict.** UTF-8 in strings, 10-byte varints, 5-byte tags and lengths, field numbers and wire
  types, group nesting, and a depth limit of 100 are checked everywhere, also in unknown fields.
- **Zero copy.** A message decodes into a caller's arena of words; strings and bytes are spans of
  the input. Merging, packed and unpacked forms, oneofs, `optional` and recursive types included.
- **Deterministic encoding**, in one backward pass, without a size pass.
- **Proven laws.** 104 laws by the Clever kernel: the varint codec against its byte-by-byte
  definition, ZigZag, tags, little-endian words, cursors that never wrap, the UTF-8 tables. The
  loops and the message code are tested, not proven; [docs/DESIGN.md](docs/DESIGN.md) §7 says
  exactly what is which.
- **Tested against everyone.** An independent model, C++ protobuf 36.2, upb and prost 0.14.6 on
  60,000 random valid and malformed messages (natively, under ASan/UBSan, in wasm); 240,000
  fuzz iterations under ASan/UBSan; 2,219 vectors with expected results; UTF-8 on 65 million
  strings; 49 planted bugs, all caught.
- **Speed.** [BENCHMARKS.md](BENCHMARKS.md) has every row, with what each library does
  differently. Two final sessions (Apple M5 Max, 26 rows; ratio = Clever's time /
  the other's; within 5% is a tie): against **prost** 26 wins of 26 (geometric mean 0.35 to 0.36);
  against **upb** with string aliasing, the closest design, 22 of 22 (0.44); against **C++
  protobuf** on an arena 14 wins of 16 (0.30), reusing a message 14 of 16 (0.31), and on its
  other 10 rows (encode, raw varints) 8 of 10 (0.65 to 0.66). **The losses**, to C++ protobuf:
  `orderbook-64K` decode (large packed varints; 1.09 to 1.10 reusing a message, 1.04 and 1.06 on
  an arena) and encoding mostly-one-byte raw varints (1.05 and 1.06). The ties are packed
  order-book rows. Much of the gap to prost and C++ is that they copy strings and (prost)
  allocate each one: Clever's strings are spans of the input.

## Use

```sh
tools/protoc_clever.py my.proto --clv src/schemas.clvr --entry src/api.clvr \
    --entry-base src/api.in --header my_schemas.h --roots MyMessage
tools/dist.sh        # include/clever_proto.h; out/dist/clever_proto.c, .wasm
```

```c
#include "clever_proto.h"
#include "clever_proto_schemas.h"

uint64_t arena[4096];   /* clever_proto_arena_bound_AddressBook(n) words always suffice */
uint64_t used = clever_proto_decode_AddressBook(buf, n, arena, 4096);
if (clever_proto_is_error(used)) { /* clever_proto_error_code(used), _error_pos(used) */ }

uint64_t people = arena[1 + CP_AddressBook_people];             /* the root record is at word 1 */
for (uint32_t i = 0; i < cp_count(people); i++) {
  uint64_t p = arena[arena[1 + CP_AddressBook_people + 1] + i]; /* a Person's record */
  uint64_t name = arena[p + CP_Person_name];                    /* a span of buf */
  printf("%.*s %d\n", (int)cp_len(name), (const char *)buf + cp_off(name), (int32_t)arena[p + CP_Person_id]);
}

uint8_t out[4096];      /* the message and 32 bytes */
uint64_t at = clever_proto_encode_AddressBook(out, sizeof out, buf, n, arena, used, 1);
/* the message is out[at .. sizeof out) */
```

`tests/c/smoke.c` also builds a message by hand. The codec never writes outside the buffers it is
given; a short one is an error result.

Limits: no `map`, `import`, services, groups or proto2 in schemas (the compiler says so); unknown
fields are dropped, not kept; inputs below 2 GiB.

## Layout

| path | |
|---|---|
| `src/varint.clvr` `wire.clvr` `batch.clvr` `utf8.clvr` `errors.clvr` | the runtime |
| `src/schemas.clvr`, `src/api.clvr` | generated from `proto/` (and `src/api.in`) by `tools/gen.sh` |
| `src/laws.clvr`, `src/tested.clvr` | proven laws; tested ones |
| `tools/protoc_clever.py` | the schema compiler |
| `proto/` | telemetry (OpenTelemetry-style), order book, address book, and a message of every type |
| `include/` | the C headers |
| `tests/` | `run.sh [--full]` is the gate |
| `bench/` | `run.sh NAME`; raw logs in `results/` |

## Build and test

Needs the Clever compiler (`tools/pin_compiler.sh`, or `CLEVER_BIN`), clang, Python 3, node, wabt,
lld, cargo (offline crates) and protobuf 36 with upb (Homebrew).

```sh
tools/pin_compiler.sh && tools/gen.sh && tools/dist.sh
tests/run.sh --full
bench/run.sh native
```
