// Checks that signal wait timeouts (which run on the runtime's fast clock) are accurate,
// including when the very first use of the clock happens on several threads at once.
#include <hsa/hsa.h>
#include <hsa/hsa_ext_amd.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>
static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main() {
  if (hsa_init() != HSA_STATUS_SUCCESS) { printf("hsa_init failed\n"); return 2; }
  uint64_t freq = 0; hsa_system_get_info(HSA_SYSTEM_INFO_TIMESTAMP_FREQUENCY, &freq);
  int bad = 0, total = 0;
  auto wait_once = [&](double want_ms, hsa_wait_state_t state, double* got) {
    hsa_signal_t sig; hsa_signal_create(1, 0, nullptr, &sig);
    double t = ms();
    hsa_signal_wait_scacquire(sig, HSA_SIGNAL_CONDITION_EQ, 0, (uint64_t)(want_ms * 1e-3 * freq), state);
    *got = ms() - t;
    hsa_signal_destroy(sig);
  };
  // A wait must never return early. An active wait spins on the fast clock alone, so it must
  // also end on time; a blocked wait may overshoot by the kernel's wake-up latency.
  auto check = [&](double want, double got, bool active) {
    ++total;
    const double late = active ? std::max(0.1, want * 0.01) : std::max(8.0, want * 0.05);
    const bool ok = (got >= want - 0.05) && (got <= want + late);
    if (!ok) ++bad;
    return ok;
  };
  // First use of the clock: 8 threads at once, immediately after init.
  { const int T = 8; std::vector<double> got(T); std::vector<std::thread> th;
    for (int i = 0; i < T; ++i) th.emplace_back([&, i] { wait_once(20.0, HSA_WAIT_STATE_BLOCKED, &got[i]); });
    for (auto& t : th) t.join();
    printf("first use, 8 threads, blocked, 20 ms timeout:");
    for (double g : got) { printf(" %.2f", g); check(20.0, g, false); }
    printf(" ms\n"); }
  for (double want : {0.2, 1.0, 5.0, 50.0, 250.0, 1000.0}) {
    double g; wait_once(want, HSA_WAIT_STATE_ACTIVE, &g);
    bool ok = check(want, g, true);
    printf("active  timeout %7.1f ms -> waited %8.3f ms (%+.3f%%) %s\n", want, g, 100 * (g - want) / want, ok ? "" : "  <-- off");
  }
  for (double want : {5.0, 50.0, 250.0}) {
    double g; wait_once(want, HSA_WAIT_STATE_BLOCKED, &g);
    bool ok = check(want, g, false);
    printf("blocked timeout %7.1f ms -> waited %8.3f ms %s\n", want, g, ok ? "" : "  <-- off");
  }
  hsa_shut_down();
  printf("%s: %d waits, %d outside tolerance\n", bad ? "FAILED" : "PASSED", total, bad);
  return bad ? 1 : 0;
}
