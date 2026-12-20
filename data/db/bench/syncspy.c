// Counts the durability primitives a process issues (DYLD_INSERT_LIBRARIES): which engine
// calls fcntl(F_FULLFSYNC), fcntl(F_BARRIERFSYNC), fsync, fdatasync, msync(MS_SYNC).
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
static long full, barrier, fs, fds, ms;
__attribute__((visibility("default"))) void syncspy_reset(void) { full = barrier = fs = fds = ms = 0; }
__attribute__((visibility("default"))) void syncspy_print(const char *what) {
  printf("sync %s F_FULLFSYNC=%ld F_BARRIERFSYNC=%ld fsync=%ld fdatasync=%ld msync=%ld\n", what, full, barrier, fs, fds, ms);
}
static int my_fcntl(int fd, int cmd, ...) {
  va_list ap;
  va_start(ap, cmd);
  void *a = va_arg(ap, void *);
  va_end(ap);
  if (cmd == F_FULLFSYNC) full++;
  if (cmd == F_BARRIERFSYNC) barrier++;
  return fcntl(fd, cmd, a);
}
static int my_fsync(int fd) { fs++; return fsync(fd); }
extern int fdatasync(int);
static int my_fdatasync(int fd) { fds++; return fdatasync(fd); }
static int my_msync(void *p, size_t n, int f) { if (f & MS_SYNC) ms++; return msync(p, n, f); }
#define I(a, b) __attribute__((used, section("__DATA,__interpose"))) static struct { const void *n, *o; } i_##b = {(void *)a, (void *)b};
I(my_fcntl, fcntl) I(my_fsync, fsync) I(my_fdatasync, fdatasync) I(my_msync, msync)
