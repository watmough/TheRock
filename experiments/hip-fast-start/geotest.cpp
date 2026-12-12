// Creates a queue on the AIE agent three times. With a geometry failure injected into the first
// attempt (see failgeo.c), the first must fail and the later ones succeed.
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
  for (auto a : agents) {
    hsa_device_type_t dt; hsa_agent_get_info(a, HSA_AGENT_INFO_DEVICE, &dt);
    if (dt != HSA_DEVICE_TYPE_AIE) continue;
    uint32_t qmin = 0; hsa_agent_get_info(a, HSA_AGENT_INFO_QUEUE_MIN_SIZE, &qmin);
    for (int i = 1; i <= 3; ++i) {
      hsa_queue_t* q = nullptr;
      hsa_status_t s = hsa_queue_create(a, qmin, HSA_QUEUE_TYPE_SINGLE, nullptr, nullptr, 0, 0, &q);
      printf("queue create attempt %d: status=0x%x %s\n", i, (unsigned)s, s == HSA_STATUS_SUCCESS ? "(success)" : "(error)");
      if (s == HSA_STATUS_SUCCESS) hsa_queue_destroy(q);
    }
  }
  hsa_shut_down();
  return 0;
}
