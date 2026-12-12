// Creates a queue on the AIE agent three times and reports how many AIE agents there are.
// Run under failgeo.c's shim: with a failure injected into the first geometry or version query,
// the first attempt must fail and the later ones succeed; with a foreign vendor ID served for
// the device, there must be no AIE agent.
//
// Build: g++ -O1 -std=c++17 -I$S/include geotest.cpp -o geotest -L$S/lib -lhsa-runtime64
#include <hsa/hsa.h>
#include <hsa/hsa_ext_amd.h>
#include <cstdio>
#include <vector>
static std::vector<hsa_agent_t> agents;
int main() {
  if (hsa_init() != HSA_STATUS_SUCCESS) return 2;
  hsa_iterate_agents([](hsa_agent_t a, void*) { agents.push_back(a); return HSA_STATUS_SUCCESS; }, nullptr);
  int aie_agents = 0;
  for (auto a : agents) {
    hsa_device_type_t dt; hsa_agent_get_info(a, HSA_AGENT_INFO_DEVICE, &dt);
    if (dt != HSA_DEVICE_TYPE_AIE) continue;
    ++aie_agents;
    uint32_t qmin = 0; hsa_agent_get_info(a, HSA_AGENT_INFO_QUEUE_MIN_SIZE, &qmin);
    for (int i = 1; i <= 3; ++i) {
      hsa_queue_t* q = nullptr;
      hsa_status_t s = hsa_queue_create(a, qmin, HSA_QUEUE_TYPE_SINGLE, nullptr, nullptr, 0, 0, &q);
      printf("queue create attempt %d: status=0x%x %s\n", i, (unsigned)s, s == HSA_STATUS_SUCCESS ? "(success)" : "(error)");
      if (s == HSA_STATUS_SUCCESS) hsa_queue_destroy(q);
    }
  }
  printf("agents: %zu, of which AIE: %d\n", agents.size(), aie_agents);
  hsa_shut_down();
  return 0;
}
