/* hle_scan.c — alat pencari nilai di memori game (diagnostik, config.ini memory_scan=true).
   Dipakai untuk menemukan penghitung yang turun 1 tiap kali sesuatu dipakai (mis. jatah skill Mitama).
   Tekan L3 + minus: ambil rekaman memori. Urutan: tekan (dasar), pakai skill, tekan, pakai skill lagi, tekan, ...
   Tiap tekan setelah yang pertama hanya menyisakan byte yang turun tepat 1 sejak rekaman sebelumnya (dan pada tekanan
   sebelumnya juga). Hasil ditulis ke log sebagai baris [scan]. Satu rekaman maksimal 300 MB; blok > 4 MB dilewati. */
#include "recomp_funcs.h"
#include "guest_heap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCAN_CAP (300u << 20)
#define BLOCK_MAX (4u << 20)
#define IMAGE_AT 0x818F4000u
#define IMAGE_LEN 0x324030u

typedef struct { uint32_t addr, len; uint8_t *data; } Blk;
typedef struct { Blk *b; unsigned n, cap; size_t bytes; } Snap;

static Snap prev, cur;
static uint32_t *cand;
static unsigned ncand, stage;
static int was_down;

static void snap_free(Snap *s) {
    for (unsigned i = 0; i < s->n; i++) free(s->b[i].data);
    free(s->b); memset(s, 0, sizeof *s);
}
static void add_block(uint32_t addr, uint32_t len, void *arg) {
    Snap *s = arg;
    if (len > BLOCK_MAX || s->bytes + len > SCAN_CAP) return;
    if (s->n == s->cap) {
        unsigned cap = s->cap ? s->cap * 2 : 4096;
        Blk *nb = realloc(s->b, cap * sizeof *nb);
        if (!nb) return;
        s->b = nb; s->cap = cap;
    }
    uint8_t *d = malloc(len);
    if (!d) return;
    memcpy(d, MEM + addr, len);
    s->b[s->n++] = (Blk){ addr, len, d };
    s->bytes += len;
}
static void walk_cb(uint32_t user, uint32_t size, void *arg) { add_block(user, size, arg); }

/* nilai byte di alamat pada rekaman s; -1 bila tidak ada */
static int value_at(const Snap *s, uint32_t a) {
    unsigned lo = 0, hi = s->n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (s->b[mid].addr + s->b[mid].len <= a) lo = mid + 1; else hi = mid;
    }
    if (lo < s->n && a >= s->b[lo].addr) return s->b[lo].data[a - s->b[lo].addr];
    return -1;
}

static void take(void) {
    snap_free(&cur);
    add_block(IMAGE_AT, IMAGE_LEN, &cur);
    gheap_each_used(&g_heap, walk_cb, &cur);
    /* heap dilewati menurut urutan alamat, citra di depan: sudah terurut */
}

void hle_scan_poll(uint32_t buttons) {
    const int down = (buttons & 0x0003) == 0x0003 && !(buttons & 0x0004);   /* L3 + minus (Vita: select + L3) */
    if (!down || was_down) { was_down = down; return; }
    was_down = down;
    take();
    stage++;
    if (stage == 1) {
        fprintf(stderr, "[scan] rekaman dasar: %u blok, %zu MB\n", cur.n, cur.bytes >> 20);
    } else {
        unsigned out = 0;
        if (stage == 2) {
            uint32_t *nc = malloc(sizeof(uint32_t) * 4000000u);
            for (unsigned i = 0; nc && i < cur.n; i++) {
                const Blk *b = &cur.b[i];
                for (uint32_t k = 0; k < b->len && out < 4000000u; k++) {
                    int old = value_at(&prev, b->addr + k);
                    if (old > 0 && b->data[k] == old - 1) nc[out++] = b->addr + k;
                }
            }
            free(cand); cand = nc;
        } else {
            for (unsigned i = 0; i < ncand; i++) {
                int old = value_at(&prev, cand[i]), now = value_at(&cur, cand[i]);
                if (old > 0 && now == old - 1) cand[out++] = cand[i];
            }
        }
        ncand = cand ? out : 0;
        fprintf(stderr, "[scan] tahap %u: %u kandidat (turun tepat 1 sejak rekaman sebelumnya)\n", stage, ncand);
        for (unsigned i = 0; i < ncand && i < 80; i++)
            fprintf(stderr, "[scan]   0x%08X = %d\n", cand[i], value_at(&cur, cand[i]));
    }
    snap_free(&prev);
    prev = cur; memset(&cur, 0, sizeof cur);
}
