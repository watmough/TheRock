// Exercises the AIE (NPU) agent through the public HSA API.
#include <hsa/hsa.h>
#include <hsa/hsa_ext_amd.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>
static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
struct Pool { hsa_amd_memory_pool_t p; };
static std::vector<hsa_agent_t> agents;
static std::vector<hsa_amd_memory_pool_t> pools;
int main() {
  double t = ms();
  hsa_status_t s = hsa_init(); printf("hsa_init: %s (%.2f ms)\n", s == HSA_STATUS_SUCCESS ? "ok" : "FAIL", ms() - t);
  hsa_iterate_agents([](hsa_agent_t a, void*) { agents.push_back(a); return HSA_STATUS_SUCCESS; }, nullptr);
  int naie = 0;
  for (auto a : agents) {
    hsa_device_type_t dt; hsa_agent_get_info(a, HSA_AGENT_INFO_DEVICE, &dt);
    char name[64] = {0}; hsa_agent_get_info(a, HSA_AGENT_INFO_NAME, name);
    printf("agent type=%d name=%s\n", (int)dt, name);
    if (dt != HSA_DEVICE_TYPE_AIE) continue;
    ++naie;
    char prod[64] = {0}; s = hsa_agent_get_info(a, (hsa_agent_info_t)HSA_AMD_AGENT_INFO_PRODUCT_NAME, prod);
    uint32_t qmin = 0, qmax = 0, qn = 0;
    hsa_agent_get_info(a, HSA_AGENT_INFO_QUEUE_MIN_SIZE, &qmin); hsa_agent_get_info(a, HSA_AGENT_INFO_QUEUE_MAX_SIZE, &qmax);
    hsa_agent_get_info(a, HSA_AGENT_INFO_QUEUES_MAX, &qn);
    printf("  AIE product=%s queue min/max=%u/%u queues_max=%u\n", prod, qmin, qmax, qn);
    pools.clear();
    hsa_amd_agent_iterate_memory_pools(a, [](hsa_amd_memory_pool_t p, void*) { pools.push_back(p); return HSA_STATUS_SUCCESS; }, nullptr);
    int i = 0;
    for (auto p : pools) {
      size_t size = 0, maxa = 0, gran = 0, rec = 0; bool allowed = false; uint32_t flags = 0;
      hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_SIZE, &size);
      hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_ALLOC_MAX_SIZE, &maxa);
      hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_RUNTIME_ALLOC_ALLOWED, &allowed);
      hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_RUNTIME_ALLOC_GRANULE, &gran);
      hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_RUNTIME_ALLOC_REC_GRANULE, &rec);
      hsa_amd_memory_pool_get_info(p, HSA_AMD_MEMORY_POOL_INFO_GLOBAL_FLAGS, &flags);
      printf("  pool %d: size=%zu max_alloc=%zu allowed=%d granule=%zu rec_granule=%zu flags=0x%x\n", i, size, maxa, allowed, gran, rec, flags);
      if (allowed) {
        void* ptr = nullptr; t = ms();
        s = hsa_amd_memory_pool_allocate(p, 65536, 0, &ptr);
        double ta = ms() - t;
        bool rw = false;
        if (s == HSA_STATUS_SUCCESS && ptr) { memset(ptr, 0x5a, 65536); rw = ((unsigned char*)ptr)[65535] == 0x5a; }
        hsa_status_t f = (s == HSA_STATUS_SUCCESS) ? hsa_amd_memory_pool_free(ptr) : HSA_STATUS_ERROR;
        printf("    allocate 64K: status=0x%x ptr=%s readwrite=%d free=0x%x (%.2f ms)\n", (unsigned)s, ptr ? "non-null" : "null", rw, (unsigned)f, ta);
      }
      ++i;
    }
    hsa_queue_t* q = nullptr; t = ms();
    s = hsa_queue_create(a, qmin ? qmin : 64, HSA_QUEUE_TYPE_SINGLE, nullptr, nullptr, 0, 0, &q);
    printf("  hsa_queue_create: status=0x%x (%.2f ms)\n", (unsigned)s, ms() - t);
    if (s == HSA_STATUS_SUCCESS) { s = hsa_queue_destroy(q); printf("  hsa_queue_destroy: status=0x%x\n", (unsigned)s); }
  }
  printf("AIE agents: %d\n", naie);
  t = ms(); s = hsa_shut_down(); printf("hsa_shut_down: %s (%.2f ms)\n", s == HSA_STATUS_SUCCESS ? "ok" : "FAIL", ms() - t);
  return 0;
}
