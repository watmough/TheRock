// LD_PRELOAD shim: timestamps of counted-queue acquire/release and the first signal wait per thread.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int tid(void) { return (int)syscall(SYS_gettid); }
typedef struct { uint64_t handle; } sig_t;
int hsa_amd_counted_queue_acquire(uint64_t agent, int type, int prio, void* cb, void* data, uint32_t flags, void** queue) {
  static int (*real)(uint64_t, int, int, void*, void*, uint32_t, void**);
  if (!real) real = dlsym(RTLD_NEXT, "hsa_amd_counted_queue_acquire");
  double a = now_ms(); int r = real(agent, type, prio, cb, data, flags, queue); double b = now_ms();
  fprintf(stderr, "CQ %d acquire enter %.3f leave %.3f\n", tid(), a, b); return r;
}
int hsa_amd_counted_queue_release(void* queue) {
  static int (*real)(void*);
  if (!real) real = dlsym(RTLD_NEXT, "hsa_amd_counted_queue_release");
  double a = now_ms(); int r = real(queue); double b = now_ms();
  fprintf(stderr, "CQ %d release enter %.3f leave %.3f\n", tid(), a, b); return r;
}
static __thread int waits;
int64_t hsa_signal_wait_scacquire(uint64_t sig, int cond, int64_t cmp, uint64_t timeout, int hint) {
  static int64_t (*real)(uint64_t, int, int64_t, uint64_t, int);
  if (!real) real = dlsym(RTLD_NEXT, "hsa_signal_wait_scacquire");
  double a = now_ms(); int64_t r = real(sig, cond, cmp, timeout, hint); double b = now_ms();
  if (waits++ < 2) fprintf(stderr, "CQ %d wait%d enter %.3f leave %.3f\n", tid(), waits, a, b);
  return r;
}
int hsa_amd_memory_pool_allocate(uint64_t pool, size_t size, uint32_t flags, void** ptr) {
  static int (*real)(uint64_t, size_t, uint32_t, void**);
  if (!real) real = dlsym(RTLD_NEXT, "hsa_amd_memory_pool_allocate");
  double a = now_ms(); int r = real(pool, size, flags, ptr); double b = now_ms();
  fprintf(stderr, "CQ %d alloc enter %.3f leave %.3f\n", tid(), a, b); return r;
}
