# Puts the clever-pq static library where cgo looks (lib/<target>/, ignored by git) and tests.
#
#   make test                              # builds the core with ../../tools/ffi.sh if needed
#   make test CLEVER_PQ_LIB=/path/to/libclv_pq.a
#
# Algorithm families that the header (CLEVER_PQ_H, default ../../include/clever_pq.h) does not
# declare are compiled out with build tags.

REPO   := $(abspath ../..)
TARGET := $(shell $(REPO)/tools/ffi.sh --target)
BUILT  := $(REPO)/out/ffi/pq/lib/$(TARGET)/libclv_pq.a
SRC    := $(abspath $(or $(CLEVER_PQ_LIB),$(BUILT)))
HDR    := $(abspath $(or $(CLEVER_PQ_H),$(REPO)/include/clever_pq.h))
LIB    := lib/$(TARGET)/libclv_pq.a

has = $(shell grep -q '$(1)' '$(HDR)' 2>/dev/null && echo yes)
TAGS := $(strip \
	$(if $(call has,pq_slhdsa_shake_256f_verify_prehash),,clever_pq_no_slhdsa) \
	$(if $(call has,pq_mlkem1024_check_dk),,clever_pq_no_mlkem) \
	$(if $(call has,pq_mldsa87_verify_mu),,clever_pq_no_mldsa))
comma := ,
empty :=
space := $(empty) $(empty)

.PHONY: lib test vet
$(BUILT):
	$(REPO)/tools/ffi.sh
lib: $(SRC)
	@mkdir -p $(dir $(LIB))
	@cmp -s '$(SRC)' $(LIB) || cp '$(SRC)' $(LIB)
	@echo "clever-pq: $(SRC) [tags: $(or $(TAGS),none)]"
# the go build cache does not track the library, so its hash goes into the C flags
HASH = $(shell cksum < $(LIB) | cut -d' ' -f1)
test: lib
	CGO_CFLAGS="-O2 -DCLEVER_PQ_LIB_CKSUM_$(HASH)" go test -count=1 -tags '$(subst $(space),$(comma),$(TAGS))' $(GOTESTFLAGS) ./...
vet: lib
	go vet -tags '$(subst $(space),$(comma),$(TAGS))' ./...
