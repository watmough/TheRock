// Latency of the first signal waits in a process (ROCR only, no HIP).
//
//   firstwait          waits right after hsa_init()
//   firstwait sleep    waits 5 ms after hsa_init()
//   firstwait queue    creates a GPU queue first, then waits
//
// Prints, in microseconds: the first wait (already satisfied), the second, the first wait whose
// condition is not met with a zero timeout, and that again.
#include <hsa/hsa.h>
#include <hsa/hsa_ext_amd.h>

#include <time.h>

#include <chrono>
#include <cstdio>
#include <cstring>

static double us(std::chrono::steady_clock::time_point a) {
  return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count();
}

static hsa_status_t FindGpu(hsa_agent_t agent, void* data) {
  hsa_device_type_t type;
  hsa_agent_get_info(agent, HSA_AGENT_INFO_DEVICE, &type);
  if (type == HSA_DEVICE_TYPE_GPU) {
    *static_cast<hsa_agent_t*>(data) = agent;
    return HSA_STATUS_INFO_BREAK;
  }
  return HSA_STATUS_SUCCESS;
}

int main(int argc, char** argv) {
  const bool with_queue = argc > 1 && !strcmp(argv[1], "queue");
  const bool with_sleep = argc > 1 && !strcmp(argv[1], "sleep");
  if (hsa_init() != HSA_STATUS_SUCCESS) return 1;
  hsa_queue_t* queue = nullptr;
  if (with_queue) {
    hsa_agent_t gpu{};
    hsa_iterate_agents(FindGpu, &gpu);
    if (hsa_queue_create(gpu, 4096, HSA_QUEUE_TYPE_MULTI, nullptr, nullptr, 0, 0, &queue) !=
        HSA_STATUS_SUCCESS) {
      return 2;
    }
  }
  if (with_sleep) {
    struct timespec ts = {0, 5000000};
    nanosleep(&ts, nullptr);
  }
  hsa_signal_t sig;
  if (hsa_signal_create(1, 0, nullptr, &sig) != HSA_STATUS_SUCCESS) return 3;
  double t[4];
  auto a = std::chrono::steady_clock::now();
  hsa_signal_wait_scacquire(sig, HSA_SIGNAL_CONDITION_EQ, 1, 0, HSA_WAIT_STATE_ACTIVE);
  t[0] = us(a);
  a = std::chrono::steady_clock::now();
  hsa_signal_wait_scacquire(sig, HSA_SIGNAL_CONDITION_EQ, 1, 0, HSA_WAIT_STATE_ACTIVE);
  t[1] = us(a);
  a = std::chrono::steady_clock::now();
  hsa_signal_wait_scacquire(sig, HSA_SIGNAL_CONDITION_EQ, 0, 0, HSA_WAIT_STATE_ACTIVE);
  t[2] = us(a);
  a = std::chrono::steady_clock::now();
  hsa_signal_wait_scacquire(sig, HSA_SIGNAL_CONDITION_EQ, 0, 0, HSA_WAIT_STATE_ACTIVE);
  t[3] = us(a);
  printf("first %.1f second %.1f zero-timeout %.1f again %.1f\n", t[0], t[1], t[2], t[3]);
  hsa_signal_destroy(sig);
  if (queue) hsa_queue_destroy(queue);
  hsa_shut_down();
  return 0;
}
