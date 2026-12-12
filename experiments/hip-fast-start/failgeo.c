// LD_PRELOAD shim: makes the first FAIL_GEOMETRY_COUNT geometry queries to the NPU fail with EIO.
// Used with geotest.cpp to check that a failed query is reported and then made again.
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
#include <drm/drm.h>
#include "amdxdna_accel.h"
static int remaining = -1;
int ioctl(int fd, unsigned long request, ...) {
  static int (*real)(int, unsigned long, ...) = 0;
  if (!real) real = dlsym(RTLD_NEXT, "ioctl");
  va_list ap; va_start(ap, request); void* arg = va_arg(ap, void*); va_end(ap);
  if (request == DRM_IOCTL_AMDXDNA_GET_INFO && arg &&
      ((struct amdxdna_drm_get_info*)arg)->param == DRM_AMDXDNA_QUERY_AIE_METADATA) {
    if (remaining < 0) { const char* e = getenv("FAIL_GEOMETRY_COUNT"); remaining = e ? atoi(e) : 0; }
    if (remaining > 0) { --remaining; fprintf(stderr, "[shim] failing geometry query (EIO)\n"); errno = EIO; return -1; }
    fprintf(stderr, "[shim] geometry query passed through\n");
  }
  return real(fd, request, arg);
}
