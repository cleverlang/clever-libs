# frozen_string_literal: true

require "mkmf"

ext_dir = File.expand_path(__dir__)
repo_root = File.expand_path("../../../..", ext_dir)
include_dir = ENV["CLEVER_PQ_INCLUDE"] || File.join(repo_root, "include")
c_bind_dir = ENV["CLEVER_PQ_C_DIR"] || File.join(repo_root, "bindings", "c")

# The core, compiled straight from LLVM IR by tools/ffi.sh.
host = RbConfig::CONFIG["host_os"]
cpu = RbConfig::CONFIG["host_cpu"]
arm = cpu =~ /arm64|aarch64/
target = if host =~ /darwin/ && arm then "darwin-arm64"
         elsif host =~ /linux/ && arm then "linux-arm64"
         elsif host =~ /linux/ && cpu =~ /x86_64|x64/ then "linux-x86_64"
         end
core_lib = ENV["CLEVER_PQ_LIB"] || File.join(repo_root, "out/ffi/pq/lib", target.to_s, "libclv_pq.a")
abort("clever_pq: #{core_lib} not found (run crypto/pq/tools/ffi.sh or set CLEVER_PQ_LIB)") unless File.file?(core_lib)

$INCFLAGS << " -I#{include_dir} -I#{c_bind_dir}"
$CFLAGS << " -O3 -DNDEBUG -std=c11"
$LOCAL_LIBS << " #{core_lib}"

is_windows = RbConfig::CONFIG["host_os"] =~ /mswin|mingw|cygwin/
unless is_windows
  $CFLAGS << " -DCLEVER_PQ_HAS_SIGNER=1"
  $LDFLAGS << " -lpthread"
end

# The signer is compiled through a wrapper in ext_dir, so mkmf writes no .o into bindings/c/.
File.write(File.join(ext_dir, "signer_shim.c"), <<~C)
  #ifndef _POSIX_C_SOURCE
  #define _POSIX_C_SOURCE 200809L
  #endif
  #if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
  #define _DARWIN_C_SOURCE
  #endif
  #ifdef CLEVER_PQ_HAS_SIGNER
  #include "#{File.join(c_bind_dir, 'clever_pq_signer.c')}"
  #endif
C

$srcs = ["clever_pq_rb.c", "signer_shim.c"]
create_makefile("clever_pq/clever_pq_ext")
