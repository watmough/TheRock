// LD_PRELOAD shim: hides loaded objects whose name contains "amd_comgr" from dl_iterate_phdr,
// as if Comgr were linked in statically or loaded under another name.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <link.h>
#include <string.h>
struct wrap { int (*cb)(struct dl_phdr_info*, size_t, void*); void* data; };
static int filter(struct dl_phdr_info* info, size_t size, void* p) {
  struct wrap* w = p;
  if (info->dlpi_name && strstr(info->dlpi_name, "amd_comgr")) return 0;
  return w->cb(info, size, w->data);
}
int dl_iterate_phdr(int (*cb)(struct dl_phdr_info*, size_t, void*), void* data) {
  static int (*real)(int (*)(struct dl_phdr_info*, size_t, void*), void*);
  if (!real) real = dlsym(RTLD_NEXT, "dl_iterate_phdr");
  struct wrap w = {cb, data};
  return real(filter, &w);
}
