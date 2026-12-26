# clever-pq native build (static + shared C/C++ library + pkg-config). The core is compiled
# straight from LLVM IR by tools/ffi.sh (tools/ffi/ship.py); only the pthread signer is C.
#
# Usage:
#   make                   # build out/lib/libclever_pq.a and shared library
#   make CORE_LIB=x.a      # link another build of the core
#   make PORTABLE=1        # build the C signer without -mcpu=native / -march=native
#   make install PREFIX=/usr/local
#   make test-cpp          # compile & run C++20 wrapper tests
#   make clean

CC        ?= cc
CXX       ?= c++
AR        ?= ar
PREFIX    ?= /usr/local
PORTABLE  ?= 0
SIGNER    ?= 1

UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)

CFLAGS_BASE := -O3 -DNDEBUG -fPIC -Iinclude -Ibindings/c
ifeq ($(PORTABLE),0)
  ifeq ($(UNAME_M),arm64)
    CFLAGS_BASE += -mcpu=native
  else ifeq ($(UNAME_M),aarch64)
    CFLAGS_BASE += -mcpu=native
  else
    CFLAGS_BASE += -march=native
  endif
endif

OUT_DIR := out/lib
TARGET := $(shell tools/ffi.sh --target)
DEFAULT_CORE := out/ffi/pq/lib/$(TARGET)/libclv_pq.a
CORE_LIB ?= $(DEFAULT_CORE)
STATIC_LIB := $(OUT_DIR)/libclever_pq.a

ifeq ($(UNAME_S),Darwin)
  SHARED_LIB := $(OUT_DIR)/libclever_pq.dylib
  SHARED_FLAGS := -dynamiclib -Wl,-install_name,$(PREFIX)/lib/libclever_pq.dylib
else
  SHARED_LIB := $(OUT_DIR)/libclever_pq.so
  SHARED_FLAGS := -shared -Wl,-soname,libclever_pq.so.0
endif

OBJS := $(OUT_DIR)/clv_pq.o
LDFLAGS_LIB :=
ifeq ($(SIGNER),1)
  OBJS += $(OUT_DIR)/clever_pq_signer.o
  LDFLAGS_LIB += -lpthread
endif

.PHONY: all static shared pc install test-cpp test-bindings clean

all: static shared pc

static: $(STATIC_LIB)

shared: $(SHARED_LIB)

pc: $(OUT_DIR)/clever-pq.pc

$(OUT_DIR):
	@mkdir -p $(OUT_DIR)

$(DEFAULT_CORE): ffi.toml clever.toml $(shell find src -name '*.clvr')
	tools/ffi.sh

# the archive holds one object: the whole core
$(OUT_DIR)/clv_pq.o: $(CORE_LIB) | $(OUT_DIR)
	cd $(OUT_DIR) && $(AR) x $(abspath $(CORE_LIB)) clv_pq.o
	@touch $@

$(OUT_DIR)/clever_pq_signer.o: bindings/c/clever_pq_signer.c bindings/c/clever_pq_signer.h bindings/c/clever_pq_signer_jobs.h include/clever_pq.h | $(OUT_DIR)
	$(CC) $(CFLAGS_BASE) -std=c11 -c bindings/c/clever_pq_signer.c -o $@

$(STATIC_LIB): $(OBJS)
	rm -f $@
	$(AR) rcs $@ $(OBJS)

$(SHARED_LIB): $(OBJS)
	$(CC) $(SHARED_FLAGS) $(OBJS) $(LDFLAGS_LIB) -o $@

$(OUT_DIR)/clever-pq.pc: cmake/clever-pq.pc.in | $(OUT_DIR)
	@sed -e 's|@CMAKE_INSTALL_PREFIX@|$(PREFIX)|g' \
	     -e 's|@CMAKE_INSTALL_LIBDIR@|lib|g' \
	     -e 's|@CMAKE_INSTALL_INCLUDEDIR@|include|g' \
	     -e 's|@PROJECT_VERSION@|0.2.0|g' \
	     -e 's|@CLEVER_PQ_PC_LIBS_PRIVATE@|$(LDFLAGS_LIB)|g' \
	     cmake/clever-pq.pc.in > $@

install: all
	install -d $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib/pkgconfig
	install -m 644 $(STATIC_LIB) $(DESTDIR)$(PREFIX)/lib/
	install -m 755 $(SHARED_LIB) $(DESTDIR)$(PREFIX)/lib/
	install -m 644 include/clever_pq.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 bindings/c/clever_pq_signer.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 bindings/cpp/clever_pq.hpp $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(OUT_DIR)/clever-pq.pc $(DESTDIR)$(PREFIX)/lib/pkgconfig/

test-cpp: static
	$(CXX) -O3 -std=c++20 -Wall -Wextra -Iinclude -Ibindings/c -Ibindings/cpp \
		bindings/cpp/test_cpp.cpp $(STATIC_LIB) $(LDFLAGS_LIB) -o $(OUT_DIR)/test_cpp
	$(OUT_DIR)/test_cpp

clean:
	rm -rf $(OUT_DIR)
