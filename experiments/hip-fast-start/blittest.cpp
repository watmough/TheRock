// Correctness of the runtime's internal copy/fill kernels: every result is compared on the host.
#include <hip/hip_runtime.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
static int fails = 0, checks = 0;
#define OK(x) do { hipError_t e_ = (x); if (e_ != hipSuccess) { printf("FAIL %s: %s\n", #x, hipGetErrorString(e_)); ++fails; } } while (0)
static void expect(bool c, const char* what, size_t n) { ++checks; if (!c) { ++fails; printf("FAIL %s (size %zu)\n", what, n); } }
static void fill(std::vector<uint8_t>& v, uint32_t seed) { uint32_t x = seed * 2654435761u + 1; for (auto& b : v) { x = x * 1664525u + 1013904223u; b = uint8_t(x >> 24); } }
__global__ void k_add1(uint8_t* p, size_t n) { size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x; if (i < n) p[i] = p[i] + 1; }
int main() {
  OK(hipInit(0));
  const size_t sizes[] = {1, 3, 17, 255, 4096, 16383, 16384, 16385, 65537, 1 << 20, (1 << 20) + 13, 64u << 20};
  hipStream_t stream; OK(hipStreamCreate(&stream));
  for (size_t n : sizes) {
    std::vector<uint8_t> src(n), back(n), back2(n);
    fill(src, (uint32_t)n);
    uint8_t *d1 = nullptr, *d2 = nullptr;
    OK(hipMalloc(&d1, n + 64)); OK(hipMalloc(&d2, n + 64));
    // H2D then D2H
    OK(hipMemcpy(d1, src.data(), n, hipMemcpyHostToDevice));
    OK(hipMemcpy(back.data(), d1, n, hipMemcpyDeviceToHost));
    expect(memcmp(src.data(), back.data(), n) == 0, "H2D/D2H round trip", n);
    // D2D
    OK(hipMemcpy(d2, d1, n, hipMemcpyDeviceToDevice));
    OK(hipMemcpy(back2.data(), d2, n, hipMemcpyDeviceToHost));
    expect(memcmp(src.data(), back2.data(), n) == 0, "D2D copy", n);
    // D2D at an unaligned offset
    if (n > 8) {
      OK(hipMemcpy(d2 + 3, d1 + 1, n - 5, hipMemcpyDeviceToDevice));
      OK(hipMemcpy(back2.data(), d2 + 3, n - 5, hipMemcpyDeviceToHost));
      expect(memcmp(src.data() + 1, back2.data(), n - 5) == 0, "D2D copy, unaligned", n);
    }
    // memset 8 bit
    OK(hipMemset(d1, 0xA7, n));
    OK(hipMemcpy(back.data(), d1, n, hipMemcpyDeviceToHost));
    { bool ok = true; for (size_t i = 0; i < n; ++i) if (back[i] != 0xA7) { ok = false; break; } expect(ok, "hipMemset", n); }
    // memset 32 bit
    if (n >= 8) {
      size_t c = n / 4; OK(hipMemsetD32(d1, 0x12345678, c));
      OK(hipMemcpy(back.data(), d1, c * 4, hipMemcpyDeviceToHost));
      bool ok = true; for (size_t i = 0; i < c; ++i) { uint32_t v; memcpy(&v, &back[i * 4], 4); if (v != 0x12345678) { ok = false; break; } }
      expect(ok, "hipMemsetD32", n);
    }
    // async copies on a stream, then a kernel, then read back
    OK(hipMemcpyAsync(d1, src.data(), n, hipMemcpyHostToDevice, stream));
    k_add1<<<(unsigned)((n + 255) / 256), 256, 0, stream>>>(d1, n);
    OK(hipMemcpyAsync(back.data(), d1, n, hipMemcpyDeviceToHost, stream));
    OK(hipStreamSynchronize(stream));
    { bool ok = true; for (size_t i = 0; i < n; ++i) if (back[i] != uint8_t(src[i] + 1)) { ok = false; break; } expect(ok, "async H2D + kernel + async D2H", n); }
    // pinned host memory
    uint8_t* pin = nullptr; OK(hipHostMalloc(&pin, n, 0)); memcpy(pin, src.data(), n);
    OK(hipMemcpy(d2, pin, n, hipMemcpyHostToDevice)); memset(pin, 0, n);
    OK(hipMemcpy(pin, d2, n, hipMemcpyDeviceToHost));
    expect(memcmp(src.data(), pin, n) == 0, "pinned H2D/D2H round trip", n);
    OK(hipHostFree(pin)); OK(hipFree(d1)); OK(hipFree(d2));
  }
  // 2D copy with pitch
  { const size_t w = 1000, h = 37, hp = 1024, dp = 1280; std::vector<uint8_t> src(hp * h), back(hp * h, 0); fill(src, 77);
    uint8_t* d = nullptr; OK(hipMalloc(&d, dp * h));
    OK(hipMemcpy2D(d, dp, src.data(), hp, w, h, hipMemcpyHostToDevice));
    OK(hipMemcpy2D(back.data(), hp, d, dp, w, h, hipMemcpyDeviceToHost));
    bool ok = true; for (size_t y = 0; y < h; ++y) if (memcmp(&src[y * hp], &back[y * hp], w)) ok = false;
    expect(ok, "hipMemcpy2D round trip", w * h); OK(hipFree(d)); }
  OK(hipStreamDestroy(stream));
  printf("%s: %d checks, %d failures\n", fails ? "FAILED" : "PASSED", checks, fails);
  return fails ? 1 : 0;
}
