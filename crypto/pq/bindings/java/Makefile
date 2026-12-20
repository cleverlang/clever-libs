CC ?= cc
JAVA_HOME ?= $(shell java -XshowSettings:properties -version 2>&1 | awk '/java.home/ {print $$3}')
UNAME_S := $(shell uname -s)

ifeq ($(UNAME_S),Darwin)
  JNI_OS := darwin
  LIB_EXT := dylib
  SHFLAGS := -dynamiclib
else
  JNI_OS := linux
  LIB_EXT := so
  SHFLAGS := -shared
endif

OUT := build
JNI_LIB := $(OUT)/libclever_pq_jni.$(LIB_EXT)

.PHONY: all test clean

all: $(JNI_LIB) $(OUT)/classes/dev/cleverlang/pq/CleverPq.class

$(OUT):
	@mkdir -p $(OUT)/classes

$(JNI_LIB): jni/clever_pq_jni.c ../../dist/clever_pq.c ../../bindings/c/clever_pq_signer.c | $(OUT)
	$(CC) -O3 -DNDEBUG -fPIC -w -I../../dist -I../../bindings/c -c ../../dist/clever_pq.c -o $(OUT)/clever_pq.o
	$(CC) -O3 -DNDEBUG -fPIC -std=c11 -I../../dist -I../../bindings/c -c ../../bindings/c/clever_pq_signer.c -o $(OUT)/clever_pq_signer.o
	$(CC) -O3 -DNDEBUG -fPIC -std=c11 -I"$(JAVA_HOME)/include" -I"$(JAVA_HOME)/include/$(JNI_OS)" \
		-I../../dist -I../../bindings/c -c jni/clever_pq_jni.c -o $(OUT)/clever_pq_jni.o
	$(CC) $(SHFLAGS) $(OUT)/clever_pq.o $(OUT)/clever_pq_signer.o $(OUT)/clever_pq_jni.o -lpthread -o $@

$(OUT)/classes/dev/cleverlang/pq/CleverPq.class: src/main/java/dev/cleverlang/pq/CleverPq.java | $(OUT)
	javac -d $(OUT)/classes src/main/java/dev/cleverlang/pq/CleverPq.java

test: all
	javac -cp $(OUT)/classes -d $(OUT)/classes src/test/java/dev/cleverlang/pq/CleverPqTest.java
	java -Djava.library.path=$(OUT) -cp $(OUT)/classes dev.cleverlang.pq.CleverPqTest

clean:
	rm -rf $(OUT)
