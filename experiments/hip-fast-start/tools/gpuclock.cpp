// Compares the two GPU clocks that copy and kernel profiling depend on: the one the firmware
// stamps packets with (read from an async copy's completion signal) and the one the kernel reports
// (AMDKFD_IOC_GET_CLOCK_COUNTERS), which the runtime takes as the reference.
//
//   gpuclock [ROUNDS [SECONDS_BETWEEN]]        default: 2 rounds, 10 s apart
//
// If the firmware's time stamps are older than the kernel's value read just before the copy, the
// runtime discards them and hsa_amd_profiling_get_async_copy_time returns zeros. Seen after a
// resume from suspend: the firmware clock restarts and the kernel's does not.
#include <hsa/hsa.h>
#include <hsa/hsa_ext_amd.h>
#include <sys/ioctl.h>
#include <linux/ioctl.h>
#include <unistd.h>
#include <dirent.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

struct kfd_clock_args { uint64_t gpu, cpu, sys, freq; uint32_t gpu_id, pad; };
#define KFD_GET_CLOCK _IOWR('K', 0x05, struct kfd_clock_args)

static hsa_agent_t g_cpu, g_gpu; static bool have_cpu, have_gpu;
static hsa_status_t agent_cb(hsa_agent_t a, void*) {
  hsa_device_type_t t; hsa_agent_get_info(a, HSA_AGENT_INFO_DEVICE, &t);
  if (t == HSA_DEVICE_TYPE_CPU && !have_cpu) { g_cpu = a; have_cpu = true; }
  if (t == HSA_DEVICE_TYPE_GPU && !have_gpu) { g_gpu = a; have_gpu = true; }
  return HSA_STATUS_SUCCESS;
}
static hsa_status_t pool_cb(hsa_amd_memory_pool_t p, void* data) {
  hsa_amd_segment_t seg; bool alloc = false;
  hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_SEGMENT, &seg);
  hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_RUNTIME_ALLOC_ALLOWED, &alloc);
  if (seg != HSA_AMD_SEGMENT_GLOBAL || !alloc) return HSA_STATUS_SUCCESS;
  *static_cast<hsa_amd_memory_pool_t*>(data) = p;
  return HSA_STATUS_INFO_BREAK;
}
static int find_kfd_fd() {
  DIR* d = opendir("/proc/self/fd"); dirent* e; int found = -1;
  while ((e = readdir(d))) {
    char path[64], tgt[256]; snprintf(path, sizeof path, "/proc/self/fd/%s", e->d_name);
    ssize_t n = readlink(path, tgt, sizeof tgt - 1); if (n <= 0) continue; tgt[n] = 0;
    if (!strcmp(tgt, "/dev/kfd")) { found = atoi(e->d_name); break; }
  }
  closedir(d); return found;
}
static double now(clockid_t c) { timespec t; clock_gettime(c, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

int main(int argc, char** argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 2; int gap = argc > 2 ? atoi(argv[2]) : 10;
  if (hsa_init() != HSA_STATUS_SUCCESS) { puts("hsa_init failed"); return 1; }
  hsa_iterate_agents(agent_cb, nullptr);
  uint32_t node = 0; hsa_agent_get_info(g_gpu, (hsa_agent_info_t)HSA_AMD_AGENT_INFO_DRIVER_NODE_ID, &node);
  char p[128]; snprintf(p, sizeof p, "/sys/class/kfd/kfd/topology/nodes/%u/gpu_id", node);
  uint32_t gpu_id = 0; { FILE* f = fopen(p, "r"); if (f) { if (fscanf(f, "%u", &gpu_id) != 1) gpu_id = 0; fclose(f);} }
  int kfd = find_kfd_fd();
  printf("node %u gpu_id %u kfd fd %d\n", node, gpu_id, kfd);
  hsa_amd_memory_pool_t cpu_pool{}, gpu_pool{};
  hsa_amd_agent_iterate_memory_pools(g_cpu, pool_cb, &cpu_pool);
  hsa_amd_agent_iterate_memory_pools(g_gpu, pool_cb, &gpu_pool);
  const size_t sz = 4 << 20; void *src = nullptr, *dst = nullptr;
  if (hsa_amd_memory_pool_allocate(cpu_pool, sz, 0, &src) || hsa_amd_memory_pool_allocate(gpu_pool, sz, 0, &dst)) { puts("alloc failed"); return 1; }
  hsa_agent_t both[2] = {g_gpu, g_cpu};
  hsa_amd_agents_allow_access(2, both, nullptr, src); hsa_amd_agents_allow_access(2, both, nullptr, dst);
  memset(src, 0x55, sz);
  hsa_amd_profiling_async_copy_enable(true);
  double first_raw = 0; uint64_t first_gpu = 0, first_sdma = 0;
  for (int i = 0; i < rounds; ++i) {
    if (i) sleep(gap);
    hsa_signal_t sig; hsa_signal_create(1, 0, nullptr, &sig);
    kfd_clock_args before{}; before.gpu_id = gpu_id; int r1 = ioctl(kfd, KFD_GET_CLOCK, &before);
    hsa_status_t st = hsa_amd_memory_async_copy(dst, g_gpu, src, g_cpu, sz, 0, nullptr, sig);
    hsa_signal_wait_scacquire(sig, HSA_SIGNAL_CONDITION_LT, 1, UINT64_MAX, HSA_WAIT_STATE_BLOCKED);
    kfd_clock_args after{}; after.gpu_id = gpu_id; int r2 = ioctl(kfd, KFD_GET_CLOCK, &after);
    const amd_signal_t* raw = reinterpret_cast<const amd_signal_t*>(sig.handle);
    uint64_t s = raw->start_ts, e = raw->end_ts;
    hsa_amd_profiling_async_copy_time_t t{}; hsa_status_t gt = hsa_amd_profiling_get_async_copy_time(sig, &t);
    printf("round %d: copy status %d ioctl %d/%d\n", i, (int)st, r1, r2);
    printf("  KFD gpu_clock_counter  before=%lu after=%lu  (cpu_raw_ns=%lu boottime_ns=%lu)\n", before.gpu, after.gpu, after.cpu, after.sys);
    printf("  SDMA timestamp packets start=%lu end=%lu (end-start=%lu)\n", s, e, e - s);
    printf("  SDMA start inside [KFD before, KFD after]? %s ; KFD_before - SDMA_start = %ld ticks\n",
           (s >= before.gpu && e <= after.gpu) ? "yes" : "NO", (long)(before.gpu - s));
    printf("  hsa_amd_profiling_get_async_copy_time: status %d start=%lu end=%lu\n", (int)gt, t.start, t.end);
    printf("  CLOCK_BOOTTIME=%.3f CLOCK_MONOTONIC_RAW=%.3f\n", now(CLOCK_BOOTTIME), now(CLOCK_MONOTONIC_RAW));
    if (i == 0) { first_raw = after.cpu * 1e-9; first_gpu = after.gpu; first_sdma = e; }
    else {
      double dt = after.cpu * 1e-9 - first_raw;
      printf("  rates since round 0 over %.3f s: KFD gpu clock %.1f ticks/s, SDMA clock %.1f ticks/s\n", dt,
             (after.gpu - first_gpu) / dt, (e - first_sdma) / dt);
    }
    hsa_signal_destroy(sig);
  }
  hsa_amd_profiling_async_copy_enable(false);
  hsa_amd_memory_pool_free(src); hsa_amd_memory_pool_free(dst);
  hsa_shut_down();
  return 0;
}
