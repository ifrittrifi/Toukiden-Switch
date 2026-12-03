/* hle_libc_alloc.c — sceClibMspace*. Pembungkus alokator libc khusus Senran tidak dipakai di Toukiden. */
#include "recomp_funcs.h"
#include "hle_util.h"
#include "guest_heap.h"
#include <string.h>

/* sceClibMspace* (dipakai librudp dan adhoc_matching): heap terpisah di dalam blok yang diberikan pemanggil.
   Handle = alamat blok. */
#define MAX_MSPACE 16
static struct { uint32_t base; GHeap heap; } mspaces[MAX_MSPACE];
static pthread_mutex_t mspace_lock = PTHREAD_MUTEX_INITIALIZER;
static GHeap *mspace_find(uint32_t handle) {
    for (int i = 0; handle && i < MAX_MSPACE; i++) if (mspaces[i].base == handle) return &mspaces[i].heap;
    return NULL;
}
void hlen_sceClibMspaceCreate(CPU *c) {        /* (memblock, size) */
    const uint32_t base = c->r[0], size = c->r[1];
    c->r[0] = 0;
    if (!base || size < 256) return;
    pthread_mutex_lock(&mspace_lock);
    int slot = -1;
    for (int i = 0; i < MAX_MSPACE; i++) {
        if (mspaces[i].base == base) { slot = i; break; }
        if (slot < 0 && !mspaces[i].base) slot = i;
    }
    if (slot >= 0) { gheap_init(&mspaces[slot].heap, base, size); mspaces[slot].base = base; c->r[0] = base; }
    pthread_mutex_unlock(&mspace_lock);
}
void hlen_sceClibMspaceDestroy(CPU *c) {
    pthread_mutex_lock(&mspace_lock);
    for (int i = 0; i < MAX_MSPACE; i++) if (c->r[0] && mspaces[i].base == c->r[0]) mspaces[i].base = 0;
    pthread_mutex_unlock(&mspace_lock);
}
void hlen_sceClibMspaceMalloc(CPU *c) { GHeap *h = mspace_find(c->r[0]); c->r[0] = h ? gheap_malloc(h, c->r[1]) : 0; }
void hlen_sceClibMspaceFree(CPU *c) { GHeap *h = mspace_find(c->r[0]); if (h && c->r[1]) gheap_free(h, c->r[1]); }
