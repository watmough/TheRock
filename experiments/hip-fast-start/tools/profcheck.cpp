// Checks the two GPU profiling queries, hsa_amd_profiling_get_async_copy_time and
// hsa_amd_profiling_get_dispatch_time, for the fault of ROCm/rocm-systems#18330: after a resume
// from suspend both returned zeros. Written to test the fix proposed in ROCm/rocm-systems#18932.
//
//   profcheck [--rounds N] [--gap S] [--idle S] [--across-suspend]
//
//   --rounds N         profiled copies and dispatch batches per phase (default 3)
//   --gap S            seconds between rounds (default 1)
//   --idle S           wait S seconds after hsa_init before the first round: the fix can only
//                      detect the clock offset if the first time stamp is read early enough
//   --across-suspend   run one phase, wait for the machine to suspend and resume, run another:
//                      the case of a process that lives through a suspend
//
// For each query a round prints the returned start and end and one of:
//   ok          non-zero, end >= start, and the interval lies inside the system-clock window the
//               program measured around the operation (5 ms slack)
//   ZERO        the runtime rejected the time stamps
//   MISPLACED   non-zero but outside that window: "by" says how far (negative = too early)
// Exit status is 0 when every round of every phase was ok.
#include <hsa/hsa.h>
#include <hsa/hsa_ext_amd.h>
#include <unistd.h>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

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
static uint64_t sys_now() { uint64_t t = 0; hsa_system_get_info(HSA_SYSTEM_INFO_TIMESTAMP, &t); return t; }
static long suspends() {
  long n = -1; FILE* f = fopen("/sys/power/suspend_stats/success", "r");
  if (f) { if (fscanf(f, "%ld", &n) != 1) n = -1; fclose(f); }
  return n;
}
static uint64_t g_freq, g_t_init; static int g_bad; static double g_gpu_freq = 100e6;

// Prints the verdict for one interval against the window [before, after] measured around it.
static void judge(const char* what, uint64_t start, uint64_t end, uint64_t before, uint64_t after,
                  uint64_t raw_start, uint64_t raw_end, uint64_t kfd_gpu_now) {
  const double ms = 1e3 / double(g_freq); const uint64_t slack = g_freq / 200;  // 5 ms
  printf("  %-8s start=%" PRIu64 " end=%" PRIu64 "  raw ticks %" PRIu64 "..%" PRIu64
         "  kernel GPU clock - raw end = %" PRId64 " ticks (lag %.1f s)\n", what, start, end, raw_start,
         raw_end, int64_t(kfd_gpu_now - raw_end), double(int64_t(kfd_gpu_now - raw_end)) / g_gpu_freq);
  if (start == 0 || end == 0) { printf("  %-8s ZERO\n", what); ++g_bad; return; }
  if (end < start) { printf("  %-8s MISPLACED end before start\n", what); ++g_bad; return; }
  double by = 0;
  if (start + slack < before) by = -double(before - start) * ms;
  else if (end > after + slack) by = double(end - after) * ms;
  if (by != 0) { printf("  %-8s MISPLACED by %.3f ms (duration %.3f ms)\n", what, by, double(end - start) * ms); ++g_bad; return; }
  printf("  %-8s ok  duration %.3f ms, starts %.3f ms after the window opens, ends %.3f ms before it closes\n",
         what, double(end - start) * ms, (double(start) - double(before)) * ms, (double(after) - double(end)) * ms);
}

int main(int argc, char** argv) {
  int rounds = 3, gap = 1, idle = 0; bool across = false;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--rounds" && i + 1 < argc) rounds = atoi(argv[++i]);
    else if (a == "--gap" && i + 1 < argc) gap = atoi(argv[++i]);
    else if (a == "--idle" && i + 1 < argc) idle = atoi(argv[++i]);
    else if (a == "--across-suspend") across = true;
    else { fprintf(stderr, "unknown argument %s\n", a.c_str()); return 2; }
  }
  setvbuf(stdout, nullptr, _IOLBF, 0);
  if (hsa_init() != HSA_STATUS_SUCCESS) { puts("hsa_init failed"); return 2; }
  hsa_system_get_info(HSA_SYSTEM_INFO_TIMESTAMP_FREQUENCY, &g_freq); g_t_init = sys_now();
  hsa_iterate_agents(agent_cb, nullptr);
  if (!have_cpu || !have_gpu) { puts("no CPU or GPU agent"); return 2; }
  { uint64_t hz = 0;   // the GPU time stamp clock's rate, to print the lag between the two clocks in seconds
    if (hsa_agent_get_info(g_gpu, (hsa_agent_info_t)HSA_AMD_AGENT_INFO_TIMESTAMP_FREQUENCY, &hz) == HSA_STATUS_SUCCESS && hz)
      g_gpu_freq = double(hz); }
  hsa_amd_memory_pool_t cpu_pool{}, gpu_pool{};
  hsa_amd_agent_iterate_memory_pools(g_cpu, pool_cb, &cpu_pool);
  hsa_amd_agent_iterate_memory_pools(g_gpu, pool_cb, &gpu_pool);
  const size_t sz = 4 << 20; void *src = nullptr, *dst = nullptr;
  if (hsa_amd_memory_pool_allocate(cpu_pool, sz, 0, &src) || hsa_amd_memory_pool_allocate(gpu_pool, sz, 0, &dst)) { puts("alloc failed"); return 2; }
  hsa_agent_t both[2] = {g_gpu, g_cpu};
  hsa_amd_agents_allow_access(2, both, nullptr, src); hsa_amd_agents_allow_access(2, both, nullptr, dst);
  memset(src, 0x55, sz);
  uint32_t qsize = 0; hsa_agent_get_info(g_gpu, HSA_AGENT_INFO_QUEUE_MAX_SIZE, &qsize);
  hsa_queue_t* queue = nullptr;
  if (hsa_queue_create(g_gpu, qsize, HSA_QUEUE_TYPE_MULTI, nullptr, nullptr, 0, 0, &queue)) { puts("queue create failed"); return 2; }
  hsa_amd_profiling_set_profiler_enabled(queue, 1);
  hsa_amd_profiling_async_copy_enable(true);
  printf("suspends since boot %ld, system clock %" PRIu64 " Hz, idle before first round %d s\n", suspends(), g_freq, idle);
  if (idle) sleep(idle);

  const int phases = across ? 2 : 1; const int NB = 4;
  for (int ph = 0; ph < phases; ++ph) {
    if (ph == 1) {
      const long s0 = suspends();
      printf("waiting for a suspend and resume (suspends so far %ld) ...\n", s0);
      while (suspends() == s0) sleep(1);
      sleep(5);
      printf("resumed: suspends since boot %ld\n", suspends());
    }
    for (int r = 0; r < rounds; ++r) {
      if (r) sleep(gap);
      printf("phase %d round %d, %.1f s after hsa_init\n", ph, r, double(sys_now() - g_t_init) / double(g_freq));
      hsa_amd_clock_counters_t cc{};
      // Copy.
      hsa_signal_t sig; hsa_signal_create(1, 0, nullptr, &sig);
      uint64_t before = sys_now();
      hsa_amd_memory_async_copy(dst, g_gpu, src, g_cpu, sz, 0, nullptr, sig);
      hsa_signal_wait_scacquire(sig, HSA_SIGNAL_CONDITION_LT, 1, UINT64_MAX, HSA_WAIT_STATE_BLOCKED);
      uint64_t after = sys_now();
      hsa_agent_get_info(g_gpu, (hsa_agent_info_t)HSA_AMD_AGENT_INFO_CLOCK_COUNTERS, &cc);
      const amd_signal_t* raw = reinterpret_cast<const amd_signal_t*>(sig.handle);
      uint64_t rs = raw->start_ts, re = raw->end_ts;
      hsa_amd_profiling_async_copy_time_t ct{}; hsa_amd_profiling_get_async_copy_time(sig, &ct);
      judge("copy", ct.start, ct.end, before, after, rs, re, cc.gpu_clock_counter);
      hsa_signal_destroy(sig);
      // Dispatch: NB barrier packets, as rocrtst's BarrierPkt_TimeStamp does. The first and last are judged.
      hsa_signal_t done[NB];
      for (int i = 0; i < NB; ++i) hsa_signal_create(1, 0, nullptr, &done[i]);
      before = sys_now();
      for (int i = 0; i < NB; ++i) {
        hsa_barrier_and_packet_t pkt; memset(&pkt, 0, sizeof pkt);
        pkt.header = HSA_PACKET_TYPE_BARRIER_AND | (1 << HSA_PACKET_HEADER_BARRIER);
        pkt.completion_signal = done[i];
        uint64_t idx = hsa_queue_load_write_index_relaxed(queue);
        hsa_queue_store_write_index_relaxed(queue, idx + 1);
        reinterpret_cast<hsa_barrier_and_packet_t*>(queue->base_address)[idx % queue->size] = pkt;
        hsa_signal_store_relaxed(queue->doorbell_signal, idx);
      }
      hsa_signal_wait_scacquire(done[NB - 1], HSA_SIGNAL_CONDITION_LT, 1, UINT64_MAX, HSA_WAIT_STATE_BLOCKED);
      after = sys_now();
      hsa_agent_get_info(g_gpu, (hsa_agent_info_t)HSA_AMD_AGENT_INFO_CLOCK_COUNTERS, &cc);
      hsa_amd_profiling_dispatch_time_t first{}, last{};
      hsa_amd_profiling_get_dispatch_time(g_gpu, done[0], &first);
      hsa_amd_profiling_get_dispatch_time(g_gpu, done[NB - 1], &last);
      const amd_signal_t* r0 = reinterpret_cast<const amd_signal_t*>(done[0].handle);
      const amd_signal_t* r1 = reinterpret_cast<const amd_signal_t*>(done[NB - 1].handle);
      judge("dispatch", first.start, last.end, before, after, r0->start_ts, r1->end_ts, cc.gpu_clock_counter);
      for (int i = 0; i < NB; ++i) hsa_signal_destroy(done[i]);
    }
  }
  hsa_amd_profiling_async_copy_enable(false);
  hsa_queue_destroy(queue);
  hsa_amd_memory_pool_free(src); hsa_amd_memory_pool_free(dst);
  hsa_shut_down();
  printf("result: %s (%d bad)\n", g_bad ? "FAILED" : "PASSED", g_bad);
  return g_bad ? 1 : 0;
}
