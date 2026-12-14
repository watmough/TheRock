// LD_PRELOAD shim for testing how the runtime handles an NPU that misbehaves.
//
//   FAIL_GEOMETRY_COUNT=n  the first n AIE geometry queries fail with EIO
//   FAIL_VERSION_COUNT=n   the first n driver version queries fail with EIO
//   FAKE_VENDOR=file       reads of an accel device's sysfs "vendor" attribute are served from file
//
// Used with geotest.cpp to check that a failed query is reported and then made again, and that
// an accel device from another vendor is not taken for an XDNA device.
//
// Build (U = rocr-runtime/runtime/hsa-runtime/core/driver/xdna/uapi in rocm-systems, S = the SDK):
//   gcc -O1 -shared -fPIC -I$U -I$S/lib/rocm_sysdeps/include -I$S/lib/rocm_sysdeps/include/libdrm \
//       failgeo.c -o failgeo.so -ldl
// Run:
//   FAIL_GEOMETRY_COUNT=1 LD_PRELOAD=./failgeo.so ./geotest
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <drm/drm.h>
#include "amdxdna_accel.h"

static int budget(const char* name, int* remaining) {
  if (*remaining < 0) { const char* e = getenv(name); *remaining = e ? atoi(e) : 0; }
  if (*remaining > 0) { --*remaining; return 1; }
  return 0;
}

int ioctl(int fd, unsigned long request, ...) {
  static int (*real)(int, unsigned long, ...) = 0;
  static int geometry = -1, version = -1;
  if (!real) real = dlsym(RTLD_NEXT, "ioctl");
  va_list ap; va_start(ap, request); void* arg = va_arg(ap, void*); va_end(ap);
  if (request == DRM_IOCTL_AMDXDNA_GET_INFO && arg) {
    const uint32_t param = ((struct amdxdna_drm_get_info*)arg)->param;
    if (param == DRM_AMDXDNA_QUERY_AIE_METADATA) {
      if (budget("FAIL_GEOMETRY_COUNT", &geometry)) { fprintf(stderr, "[shim] failing geometry query (EIO)\n"); errno = EIO; return -1; }
      fprintf(stderr, "[shim] geometry query passed through\n");
    } else if (param == DRM_AMDXDNA_QUERY_AIE_VERSION) {
      if (budget("FAIL_VERSION_COUNT", &version)) { fprintf(stderr, "[shim] failing version query (EIO)\n"); errno = EIO; return -1; }
      fprintf(stderr, "[shim] version query passed through\n");
    }
  }
  return real(fd, request, arg);
}

static const char* redirect(const char* path) {
  const char* fake = getenv("FAKE_VENDOR");
  const size_t n = strlen(path);
  if (fake && strncmp(path, "/sys/class/accel/", 17) == 0 && n > 14 && strcmp(path + n - 14, "/device/vendor") == 0) {
    fprintf(stderr, "[shim] serving %s from %s\n", path, fake);
    return fake;
  }
  return path;
}
FILE* fopen(const char* path, const char* mode) {
  static FILE* (*real)(const char*, const char*) = 0;
  if (!real) real = dlsym(RTLD_NEXT, "fopen");
  return real(redirect(path), mode);
}
FILE* fopen64(const char* path, const char* mode) {
  static FILE* (*real)(const char*, const char*) = 0;
  if (!real) real = dlsym(RTLD_NEXT, "fopen64");
  return real(redirect(path), mode);
}
