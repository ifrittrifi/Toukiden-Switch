/* guest_heap.c — allocator di ruang alamat guest (dipakai malloc/free/memalign/mspace_* dan operator new).
   Boundary-tag first-fit, alignment 16, header 16 byte di memori guest:
     [blk+0] ukuran blok (termasuk header) | bit0 = terpakai
     [blk+4] ukuran blok sebelumnya (0 = blok pertama)
     [blk+8] next free, [blk+12] prev free (hanya saat bebas)
   Pointer user = blk + 16. */
#include "recomp_funcs.h"
#include "guest_heap.h"
#include <stdio.h>
#include <pthread.h>

#define HDR 16u
#define MINBLK 32u
static inline uint32_t G32(uint32_t a) { return LD32(a); }
static inline void S32(uint32_t a, uint32_t v) { ST32(a, v); }

static void fl_remove(GHeap *h, uint32_t b) {
    uint32_t n = G32(b + 8), p = G32(b + 12);
    if (p) S32(p + 8, n); else h->free_head = n;
    if (n) S32(n + 12, p);
}
static void fl_push(GHeap *h, uint32_t b) {
    S32(b + 8, h->free_head); S32(b + 12, 0);
    if (h->free_head) S32(h->free_head + 12, b);
    h->free_head = b;
}

void gheap_init(GHeap *h, uint32_t base, uint32_t size) {
    uint32_t b = (base + 15) & ~15u;
    uint32_t end = (base + size) & ~15u;
    h->base = b; h->end = end; h->free_head = 0; h->used = 0;
    pthread_mutex_init(&h->lock, NULL);
    uint32_t sz = end - b - HDR;          /* sisakan sentinel di akhir */
    S32(b, sz); S32(b + 4, 0); fl_push(h, b);
    S32(b + sz, HDR | 1); S32(b + sz + 4, sz);   /* sentinel terpakai */
}

static uint32_t split_take(GHeap *h, uint32_t b, uint32_t need) {
    uint32_t sz = G32(b) & ~1u;
    fl_remove(h, b);
    if (sz - need >= MINBLK) {
        uint32_t r = b + need, rs = sz - need;
        S32(r, rs); S32(r + 4, need);
        S32(r + rs + 4, rs);
        fl_push(h, r);
        sz = need;
    }
    S32(b, sz | 1);
    h->used += sz;
    return b;
}

uint32_t gheap_memalign(GHeap *h, uint32_t align, uint32_t size) {
    if (align < 16) align = 16;
    uint32_t need = (size + HDR + 15) & ~15u;
    if (need < MINBLK) need = MINBLK;
    pthread_mutex_lock(&h->lock);
    for (uint32_t b = h->free_head; b; b = G32(b + 8)) {
        uint32_t sz = G32(b) & ~1u;
        uint32_t user = b + HDR;
        uint32_t au = (user + align - 1) & ~(align - 1);
        uint32_t lead = au - user;
        if (lead && lead < MINBLK) { au = (user + MINBLK + align - 1) & ~(align - 1); lead = au - user; }
        if (sz < lead + need) continue;
        if (lead) {   /* pisah bagian depan jadi blok bebas sendiri */
            fl_remove(h, b);
            uint32_t nb = b + lead, ns = sz - lead;
            S32(b, lead); fl_push(h, b);
            S32(nb, ns); S32(nb + 4, lead); S32(nb + ns + 4, ns);
            fl_push(h, nb);
            b = nb;
        }
        b = split_take(h, b, need);
        pthread_mutex_unlock(&h->lock);
        return b + HDR;
    }
    pthread_mutex_unlock(&h->lock);
    fprintf(stderr, "gheap: habis (minta %u, align %u, terpakai %u)\n", size, align, h->used);
    return 0;
}

uint32_t gheap_malloc(GHeap *h, uint32_t size) { return gheap_memalign(h, 16, size); }

void gheap_free(GHeap *h, uint32_t p) {
    if (!p) return;
    pthread_mutex_lock(&h->lock);
    uint32_t b = p - HDR;
    uint32_t sz = G32(b) & ~1u;
    h->used -= sz;
    uint32_t n = b + sz;
    if (!(G32(n) & 1)) { uint32_t ns = G32(n); fl_remove(h, n); sz += ns; }
    uint32_t ps = G32(b + 4);
    if (ps && !(G32(b - ps) & 1)) { b -= ps; fl_remove(h, b); sz += G32(b) & ~1u; }
    S32(b, sz);
    S32(b + sz + 4, sz);
    fl_push(h, b);
    pthread_mutex_unlock(&h->lock);
}

uint32_t gheap_usable(GHeap *h, uint32_t p) { (void)h; return (G32(p - HDR) & ~1u) - HDR; }

/* menelusuri blok terpakai (untuk alat pencari nilai hle_scan.c) */
void gheap_each_used(GHeap *h, void (*fn)(uint32_t user, uint32_t size, void *arg), void *arg) {
    pthread_mutex_lock(&h->lock);
    for (uint32_t b = h->base; b + HDR < h->end; ) {
        uint32_t w = G32(b), sz = w & ~1u;
        if (sz < HDR || b + sz > h->end) break;
        if (w & 1) fn(b + HDR, sz - HDR, arg);
        b += sz;
    }
    pthread_mutex_unlock(&h->lock);
}
