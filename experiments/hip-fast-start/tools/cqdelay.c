// LD_PRELOAD shim: the second thread to call hsa_amd_counted_queue_acquire first sleeps CQ_DELAY_US.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
static atomic_int calls;
int hsa_amd_counted_queue_acquire(uint64_t agent, int type, int prio, void* cb, void* data, uint32_t flags, void** queue) {
  static int (*real)(uint64_t, int, int, void*, void*, uint32_t, void**);
  if (!real) real = dlsym(RTLD_NEXT, "hsa_amd_counted_queue_acquire");
  if (atomic_fetch_add(&calls, 1) == 1) {
    const char* us = getenv("CQ_DELAY_US");
    long n = us ? atol(us) : 0;
    struct timespec t = {0, n * 1000};
    if (n > 0) nanosleep(&t, 0);
  }
  return real(agent, type, prio, cb, data, flags, queue);
}
