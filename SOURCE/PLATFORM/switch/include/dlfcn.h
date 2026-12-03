/* Switch tidak punya dlopen. renderer Vulkan Vita3K meng-include <dlfcn.h> (jalur Android); pemanggilnya tidak dipakai di Switch. */
#pragma once
#include <stddef.h>
#define RTLD_NOW 2
#define RTLD_GLOBAL 0x100
static inline void *dlopen(const char *f, int m) { (void)f; (void)m; return NULL; }
static inline void *dlsym(void *h, const char *s) { (void)h; (void)s; return NULL; }
static inline int dlclose(void *h) { (void)h; return 0; }
