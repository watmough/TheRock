// hipbench: where does the time go when a process uses the GPU through HIP?
// Sections: startup, first-use (lazy one-time costs), alloc, memcpy, launch latency,
// zero-copy host access (APU), CPU burned while waiting.
// Build: hipcc -O2 -w -fno-builtin-memcpy hipbench.cpp -o hipbench
// Run:   T0NS=$(date +%s%N) ./hipbench [section ...]   (no args = all; sections: first alloc
//        memcpy launch wait zerocopy). runbench.py runs it repeatedly and reports medians.
// Environment: HIPBENCH_BLOCKING=1 / HIPBENCH_YIELD=1 select the HIP scheduling flag,
//        HIPBENCH_SMALL=1 limits the memcpy section to sizes up to 1 MiB with 201 repetitions,
//        HIPBENCH_FAST_EXIT=1 leaves through _exit() to skip the runtime's teardown.
#include <hip/hip_runtime.h>
#include <algorithm>
#include <chrono>
#include <csetjmp>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using clk = std::chrono::steady_clock;
static inline double now_ms() {
  return std::chrono::duration<double, std::milli>(clk::now().time_since_epoch()).count();
}
static double wall_since_exec_ms() {
  const char* t0 = getenv("T0NS");
  if (!t0) return -1;
  timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
  return (ts.tv_sec * 1e9 + ts.tv_nsec - atof(t0)) / 1e6;
}
static double cpu_ms() {
  rusage r; getrusage(RUSAGE_SELF, &r);
  return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3;
}
#define CHECK(x) do { hipError_t _e = (x); if (_e != hipSuccess) { \
  printf("  !! %s -> %s (line %d)\n", #x, hipGetErrorString(_e), __LINE__); } } while (0)

__global__ void k_empty() {}
__global__ void k_saxpy(float a, const float* x, float* y, size_t n) {
  size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) y[i] = a * x[i] + y[i];
}
__global__ void k_fill(float* y, size_t n, float v) {
  size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) y[i] = v;
}
__global__ void k_spin(float* out, int iters) {
  float a = threadIdx.x * 1e-3f;
  for (int i = 0; i < iters; ++i) a = a * 1.0000001f + 1e-7f;
  if (threadIdx.x == 0 && blockIdx.x == 0) out[0] = a;
}

static double median(std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; }
static double pct(std::vector<double> v, double p) { std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, (size_t)(p * v.size()))]; }
static const char* hsize(size_t b, char* buf) {
  if (b >= (1ull << 30)) sprintf(buf, "%zuG", b >> 30);
  else if (b >= (1ull << 20)) sprintf(buf, "%zuM", b >> 20);
  else sprintf(buf, "%zuK", b >> 10);
  return buf;
}
static bool want(int argc, char** argv, const char* s) {
  if (argc <= 1) return true;
  for (int i = 1; i < argc; ++i) if (!strcmp(argv[i], s)) return true;
  return false;
}

int main(int argc, char** argv) {
  double t_enter = wall_since_exec_ms();
  double m0 = now_ms();
  // ---------------------------------------------------------------- startup
  if (getenv("HIPBENCH_BLOCKING")) CHECK(hipSetDeviceFlags(hipDeviceScheduleBlockingSync));
  if (getenv("HIPBENCH_YIELD")) CHECK(hipSetDeviceFlags(hipDeviceScheduleYield));
  double a = now_ms(); CHECK(hipInit(0)); double t_init = now_ms() - a;
  int ndev = 0; hipDeviceProp_t prop{};
  a = now_ms(); CHECK(hipGetDeviceCount(&ndev)); CHECK(hipGetDeviceProperties(&prop, 0)); double t_prop = now_ms() - a;
  size_t fmem = 0, tmem = 0; hipMemGetInfo(&fmem, &tmem);
  printf("[device] %s %s  devices=%d  mem free/total = %.1f/%.1f GiB\n", prop.name, prop.gcnArchName, ndev,
         fmem / 1073741824.0, tmem / 1073741824.0);
  printf("[startup] exec->main %.2f ms | hipInit %.2f ms | props %.2f ms\n", t_enter, t_init, t_prop);

  // ---------------------------------------------------------------- first use
  if (want(argc, argv, "first")) {
    const size_t N = 4096; float *d1 = nullptr, *d2 = nullptr; std::vector<float> h(N, 1.f);
    double t[12]; int i = 0;
    a = now_ms(); CHECK(hipMalloc(&d1, N * 4)); t[i++] = now_ms() - a;           // 0 first malloc
    a = now_ms(); CHECK(hipMalloc(&d2, N * 4)); t[i++] = now_ms() - a;           // 1 second malloc
    a = now_ms(); CHECK(hipMemcpy(d1, h.data(), N * 4, hipMemcpyHostToDevice)); t[i++] = now_ms() - a;  // 2 first h2d
    a = now_ms(); CHECK(hipMemcpy(d2, h.data(), N * 4, hipMemcpyHostToDevice)); t[i++] = now_ms() - a;  // 3 second h2d
    a = now_ms(); k_saxpy<<<N / 256, 256>>>(2.f, d1, d2, N); CHECK(hipDeviceSynchronize()); t[i++] = now_ms() - a;  // 4 first kernel
    a = now_ms(); k_saxpy<<<N / 256, 256>>>(2.f, d1, d2, N); CHECK(hipDeviceSynchronize()); t[i++] = now_ms() - a;  // 5 second kernel
    a = now_ms(); CHECK(hipMemcpy(h.data(), d2, N * 4, hipMemcpyDeviceToHost)); t[i++] = now_ms() - a;  // 6 first d2h
    a = now_ms(); CHECK(hipMemcpy(h.data(), d2, N * 4, hipMemcpyDeviceToHost)); t[i++] = now_ms() - a;  // 7 second d2h
    a = now_ms(); CHECK(hipMemcpy(d1, d2, N * 4, hipMemcpyDeviceToDevice)); t[i++] = now_ms() - a;      // 8 first d2d
    a = now_ms(); CHECK(hipMemset(d1, 0, N * 4)); t[i++] = now_ms() - a;                              // 9 first memset
    printf("[first] malloc %.3f / %.3f | h2d %.3f / %.3f | kernel %.3f / %.3f | d2h %.3f / %.3f | d2d %.3f | memset %.3f ms   (first / second, 16 KiB)  result=%g (expect 5)\n",
           t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], h[7]);
    printf("[first] main->first result %.2f ms ; exec->first result %.2f ms\n", now_ms() - m0, wall_since_exec_ms());
    hipFree(d1); hipFree(d2);
  }

  // ---------------------------------------------------------------- alloc
  if (want(argc, argv, "alloc")) {
    printf("[alloc] size : hipMalloc / first-touch fill kernel / second fill / hipFree | hipHostMalloc / hipHostFree (ms)\n");
    for (size_t sz : {size_t(4) << 10, size_t(1) << 20, size_t(64) << 20, size_t(1) << 30, size_t(4) << 30}) {
      char b[32]; float* d = nullptr; size_t n = sz / 4;
      a = now_ms(); hipError_t e = hipMalloc(&d, sz); double tm = now_ms() - a;
      if (e != hipSuccess) { printf("  %5s : hipMalloc failed %s\n", hsize(sz, b), hipGetErrorString(e)); continue; }
      unsigned blocks = (unsigned)((n + 255) / 256);
      a = now_ms(); k_fill<<<blocks, 256>>>(d, n, 1.f); CHECK(hipDeviceSynchronize()); double tf1 = now_ms() - a;
      a = now_ms(); k_fill<<<blocks, 256>>>(d, n, 2.f); CHECK(hipDeviceSynchronize()); double tf2 = now_ms() - a;
      a = now_ms(); CHECK(hipFree(d)); double tfree = now_ms() - a;
      void* hp = nullptr;
      a = now_ms(); e = hipHostMalloc(&hp, sz, 0); double thm = now_ms() - a;
      double thf = -1;
      if (e == hipSuccess) { a = now_ms(); CHECK(hipHostFree(hp)); thf = now_ms() - a; }
      printf("  %5s : %9.3f / %9.3f / %9.3f / %9.3f | %9.3f / %9.3f\n", hsize(sz, b), tm, tf1, tf2, tfree, thm, thf);
    }
  }

  // ---------------------------------------------------------------- memcpy
  if (want(argc, argv, "memcpy")) {
    printf("[memcpy] size : host memcpy | H2D pageable | H2D pinned | D2H pageable | D2H pinned | D2D   (median; ms and GB/s)\n");
    for (size_t sz : {size_t(4) << 10, size_t(64) << 10, size_t(1) << 20, size_t(16) << 20, size_t(256) << 20, size_t(1) << 30}) {
      if (getenv("HIPBENCH_SMALL") && sz > (size_t(1) << 20)) continue;
      char b[32]; int reps = sz >= (size_t(256) << 20) ? 5 : (getenv("HIPBENCH_SMALL") ? 201 : 21);
      char* pg = (char*)aligned_alloc(4096, sz); char* pg2 = (char*)aligned_alloc(4096, sz);
      memset(pg, 1, sz); memset(pg2, 2, sz);
      char* pin = nullptr; CHECK(hipHostMalloc(&pin, sz, 0)); memset(pin, 3, sz);
      char *d1 = nullptr, *d2 = nullptr; CHECK(hipMalloc(&d1, sz)); CHECK(hipMalloc(&d2, sz));
      CHECK(hipMemset(d1, 1, sz)); CHECK(hipMemset(d2, 2, sz)); CHECK(hipDeviceSynchronize());
      std::vector<double> r[6];
      for (int i = 0; i < reps; ++i) {
        a = now_ms(); memcpy(pg2, pg, sz); { volatile char sink = pg2[sz - 1]; (void)sink; } r[0].push_back(now_ms() - a);
        a = now_ms(); CHECK(hipMemcpy(d1, pg, sz, hipMemcpyHostToDevice)); r[1].push_back(now_ms() - a);
        a = now_ms(); CHECK(hipMemcpy(d1, pin, sz, hipMemcpyHostToDevice)); r[2].push_back(now_ms() - a);
        a = now_ms(); CHECK(hipMemcpy(pg, d1, sz, hipMemcpyDeviceToHost)); r[3].push_back(now_ms() - a);
        a = now_ms(); CHECK(hipMemcpy(pin, d1, sz, hipMemcpyDeviceToHost)); r[4].push_back(now_ms() - a);
        // A device-to-device hipMemcpy returns before the copy has run, so wait for it.
        a = now_ms(); CHECK(hipMemcpy(d2, d1, sz, hipMemcpyDeviceToDevice)); CHECK(hipDeviceSynchronize()); r[5].push_back(now_ms() - a);
      }
      printf("  %5s :", hsize(sz, b));
      for (auto& v : r) { double m = median(v); printf(" %9.3f ms %6.1f |", m, sz / 1e9 / (m / 1e3)); }
      printf("\n");
      free(pg); free(pg2); hipHostFree(pin); hipFree(d1); hipFree(d2);
    }
  }

  // ---------------------------------------------------------------- launch latency
  if (want(argc, argv, "launch")) {
    for (int i = 0; i < 50; ++i) { k_empty<<<1, 1>>>(); } CHECK(hipDeviceSynchronize());
    std::vector<double> rt; const int R = 2000;
    double c0 = cpu_ms(), w0 = now_ms();
    for (int i = 0; i < R; ++i) { a = now_ms(); k_empty<<<1, 1>>>(); hipDeviceSynchronize(); rt.push_back((now_ms() - a) * 1e3); }
    double w1 = now_ms() - w0, c1 = cpu_ms() - c0;
    printf("[launch] empty kernel launch+sync round trip: p50 %.1f us  p90 %.1f us  p99 %.1f us  (cpu/wall %.2f)\n",
           pct(rt, .5), pct(rt, .9), pct(rt, .99), c1 / w1);
    a = now_ms(); for (int i = 0; i < R; ++i) k_empty<<<1, 1>>>(); double t_enq = now_ms() - a; CHECK(hipDeviceSynchronize()); double t_all = now_ms() - a;
    printf("[launch] %d async launches: enqueue %.2f us each, drained after %.2f us each\n", R, t_enq * 1e3 / R, t_all * 1e3 / R);
    hipStream_t s; CHECK(hipStreamCreate(&s));
    a = now_ms(); k_empty<<<1, 1, 0, s>>>(); CHECK(hipStreamSynchronize(s)); printf("[launch] first launch on a new stream %.3f ms\n", now_ms() - a);
    CHECK(hipStreamDestroy(s));
  }

  // ---------------------------------------------------------------- waiting
  if (want(argc, argv, "wait")) {
    float* out = nullptr; CHECK(hipMalloc(&out, 4096));
    int iters = 20000;
    for (int tries = 0; tries < 8; ++tries) {      // calibrate to ~500 ms
      a = now_ms(); k_spin<<<4096, 256>>>(out, iters); CHECK(hipDeviceSynchronize()); double t = now_ms() - a;
      if (t > 300) break; iters = (int)(iters * std::min(8.0, 500.0 / std::max(t, 1.0)));
    }
    double c0 = cpu_ms(), w0 = now_ms();
    k_spin<<<4096, 256>>>(out, iters); CHECK(hipDeviceSynchronize());
    double w = now_ms() - w0, c = cpu_ms() - c0;
    printf("[wait] %.0f ms kernel: process CPU time while waiting %.1f ms (%.0f%% of one core)\n", w, c, 100 * c / w);
    hipFree(out);
  }

  // ---------------------------------------------------------------- zero copy
  if (want(argc, argv, "zerocopy")) {
    const size_t sz = size_t(256) << 20, n = sz / 4; unsigned blocks = (unsigned)((n + 255) / 256);
    // (a) is hipMalloc memory readable/writable from the host?
    float* d = nullptr; CHECK(hipMalloc(&d, sz)); k_fill<<<blocks, 256>>>(d, n, 7.f); CHECK(hipDeviceSynchronize());
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) { volatile float v = d[123]; d[124] = 9.f; _exit(v == 7.f ? 0 : 3); }
    int st = 0; waitpid(pid, &st, 0);
    // fork does not inherit device mappings reliably, so also probe with mincore-free approach: msync
    int direct = -1;
    { // probe in-process with a SIGSEGV guard
      static sigjmp_buf jb; struct sigaction sa{}, old1{}, old2{};
      sa.sa_handler = [](int) { siglongjmp(jb, 1); }; sigaction(SIGSEGV, &sa, &old1); sigaction(SIGBUS, &sa, &old2);
      if (sigsetjmp(jb, 1) == 0) { volatile float v = d[123]; direct = (v == 7.f) ? 1 : 2; } else direct = 0;
      sigaction(SIGSEGV, &old1, nullptr); sigaction(SIGBUS, &old2, nullptr);
    }
    printf("[zerocopy] host read of hipMalloc memory: %s\n", direct == 1 ? "works, correct value" : direct == 2 ? "readable but WRONG value" : "faults");
    if (direct == 1) {
      a = now_ms(); double s = 0; for (size_t i = 0; i < n; i += 1) s += d[i]; double t = now_ms() - a;
      printf("[zerocopy] host sum over 256M of device memory: %.2f ms (%.1f GB/s) sum ok=%d\n", t, sz / 1e9 / (t / 1e3), s == 7.0 * n);
    }
    // (b) kernel writing straight into pinned host memory (hipHostMalloc)
    float* hp = nullptr; a = now_ms(); CHECK(hipHostMalloc(&hp, sz, 0)); double t_hm = now_ms() - a;
    a = now_ms(); k_fill<<<blocks, 256>>>(hp, n, 3.f); CHECK(hipDeviceSynchronize()); double t_k1 = now_ms() - a;
    a = now_ms(); k_fill<<<blocks, 256>>>(hp, n, 4.f); CHECK(hipDeviceSynchronize()); double t_k2 = now_ms() - a;
    printf("[zerocopy] kernel on hipHostMalloc memory: alloc %.2f ms, fill %.2f / %.2f ms, host sees %g (expect 4)\n", t_hm, t_k1, t_k2, hp[n - 1]);
    a = now_ms(); k_fill<<<blocks, 256>>>(d, n, 5.f); CHECK(hipDeviceSynchronize()); double t_kd = now_ms() - a;
    printf("[zerocopy] same kernel on hipMalloc memory: %.2f ms\n", t_kd);
    // (c) kernel on ordinary malloc memory registered in place (hipHostRegister)
    float* up = (float*)aligned_alloc(2 << 20, sz); memset(up, 0, sz);
    a = now_ms(); hipError_t e = hipHostRegister(up, sz, hipHostRegisterDefault); double t_reg = now_ms() - a;
    if (e == hipSuccess) {
      a = now_ms(); k_fill<<<blocks, 256>>>(up, n, 6.f); CHECK(hipDeviceSynchronize()); double t_k = now_ms() - a;
      a = now_ms(); CHECK(hipHostUnregister(up)); double t_unreg = now_ms() - a;
      printf("[zerocopy] hipHostRegister 256M of malloc memory: register %.2f ms, kernel fill %.2f ms, unregister %.2f ms, host sees %g (expect 6)\n",
             t_reg, t_k, t_unreg, up[n - 1]);
    } else printf("[zerocopy] hipHostRegister failed: %s\n", hipGetErrorString(e));
    // (d) the copy this would replace
    a = now_ms(); CHECK(hipMemcpy(d, up, sz, hipMemcpyHostToDevice)); double t_cp = now_ms() - a;
    printf("[zerocopy] for comparison hipMemcpy H2D 256M pageable: %.2f ms\n", t_cp);
    free(up); hipHostFree(hp); hipFree(d);
  }

  double t_end = now_ms() - m0;
  printf("[total] main body %.2f ms ; exec->end of main %.2f ms\n", t_end, wall_since_exec_ms());
  fflush(stdout);
  if (getenv("HIPBENCH_FAST_EXIT")) _exit(0);   // skip the runtime's orderly teardown
  return 0;
}
