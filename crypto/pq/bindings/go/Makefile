# Convenience wrapper around `go test` for building against a non-default C source.
#
#   make test                                   # <repo>/dist/clever_pq.c
#   make test CLEVER_PQ_C=../../out/slh_bench/slhdsa.c
#
# cgo has no build scripts, so this target (1) passes the source to clever_pq_impl.c as
# -DCLEVER_PQ_C="...", (2) compiles out algorithm families the matching header (CLEVER_PQ_H,
# default: the source with .h) does not export, and (3) adds a hash of the source to
# CGO_CFLAGS: the go build cache does not track C files outside the package directory.

REPO        := $(abspath ../..)
SRC         := $(abspath $(or $(CLEVER_PQ_C),$(REPO)/dist/clever_pq.c))
HDR         := $(abspath $(or $(CLEVER_PQ_H),$(basename $(SRC)).h))
HASH        := $(shell (sha256sum || shasum -a 256) < '$(SRC)' 2>/dev/null | cut -c1-16)

has = $(shell grep -q '$(1)' '$(HDR)' 2>/dev/null && echo yes)
TAGS := $(strip \
	$(if $(call has,pq_slhdsa_shake_256f_verify_prehash),,clever_pq_no_slhdsa) \
	$(if $(call has,pq_mlkem1024_check_dk),,clever_pq_no_mlkem) \
	$(if $(call has,pq_mldsa87_verify_mu),,clever_pq_no_mldsa))
comma := ,
empty :=
space := $(empty) $(empty)

export CGO_CFLAGS := -O2 '-DCLEVER_PQ_C="$(SRC)"' -DCLEVER_PQ_C_SHA256_$(HASH) $(CLEVER_PQ_CFLAGS)
ifeq ($(CLEVER_PQ_NATIVE),1)
export CGO_CFLAGS += $(if $(filter arm64 aarch64,$(shell uname -m)),-mcpu=native,-march=native)
endif

.PHONY: test vet info
test: info
	go test -count=1 -tags '$(subst $(space),$(comma),$(TAGS))' $(GOTESTFLAGS) ./...
vet: info
	go vet -tags '$(subst $(space),$(comma),$(TAGS))' ./...
info:
	@test -f '$(SRC)' || { echo "clever-pq: $(SRC) does not exist" >&2; exit 1; }
	@echo "clever-pq: $(SRC) [tags: $(or $(TAGS),none)]"
