# frozen_string_literal: true

require "mkmf"

ext_dir = File.expand_path(__dir__)
repo_root = File.expand_path("../../../..", ext_dir)
dist_dir = ENV["CLEVER_PQ_DIST"] || File.join(repo_root, "dist")
c_bind_dir = ENV["CLEVER_PQ_C_DIR"] || File.join(repo_root, "bindings", "c")

pq_c = File.join(dist_dir, "clever_pq.c")
abort("clever_pq: #{pq_c} not found (set CLEVER_PQ_DIST)") unless File.file?(pq_c)

$INCFLAGS << " -I#{dist_dir} -I#{c_bind_dir}"
$CFLAGS << " -O3 -DNDEBUG -std=c11"

is_windows = RbConfig::CONFIG["host_os"] =~ /mswin|mingw|cygwin/
unless is_windows
  $CFLAGS << " -DCLEVER_PQ_HAS_SIGNER=1"
  $LDFLAGS << " -lpthread"
end

# Create tiny wrapper translation units in ext_dir so mkmf compiles cleanly without
# writing .o files into repo dist/ or bindings/c/.
File.write(File.join(ext_dir, "amalgamation_shim.c"), <<~C)
  #ifndef _POSIX_C_SOURCE
  #define _POSIX_C_SOURCE 200809L
  #endif
  #if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
  #define _DARWIN_C_SOURCE
  #endif
  #if defined(__clang__)
  #pragma clang diagnostic push
  #pragma clang diagnostic ignored "-Weverything"
  #elif defined(__GNUC__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wall"
  #pragma GCC diagnostic ignored "-Wextra"
  #endif
  #include "#{pq_c}"
  #if defined(__clang__)
  #pragma clang diagnostic pop
  #elif defined(__GNUC__)
  #pragma GCC diagnostic pop
  #endif
  #ifdef CLEVER_PQ_HAS_SIGNER
  #include "#{File.join(c_bind_dir, 'clever_pq_signer.c')}"
  #endif
C

$srcs = ["clever_pq_rb.c", "amalgamation_shim.c"]
create_makefile("clever_pq/clever_pq_ext")
