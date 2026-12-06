/* hle_scan.c — alat pencari nilai di memori game (diagnostik, config.ini memory_scan=true).
   Dipakai untuk menemukan angka yang berubah mengikuti kejadian di game (jatah skill Mitama, gauge Focus/stamina, dst.).
   Tombol (Switch): minus + L3  = turun tepat 1 (penghitung bulat)
                    minus + L   = nilai turun (bulat atau pecahan)
                    minus + R   = nilai naik
                    minus + plus= nilai sama
   Tekan pertama kali = rekaman dasar. Tiap tekan sesudahnya menyaring alamat dibanding rekaman sebelumnya, jadi
   urutannya: keadaan awal, lakukan sesuatu (mis. lari sampai Focus turun), tekan filter yang sesuai, ulangi.
   Hasil di log sebagai baris [scan]. Satu rekaman maksimal 300 MB; blok > 4 MB dilewati. */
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

/* nilai 32-bit di alamat pada rekaman s */
static int word_at(const Snap *s, uint32_t a, uint32_t *v) {
    unsigned lo = 0, hi = s->n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (s->b[mid].addr + s->b[mid].len <= a) lo = mid + 1; else hi = mid;
    }
    if (lo >= s->n || a < s->b[lo].addr || a + 4 > s->b[lo].addr + s->b[lo].len) return 0;
    memcpy(v, s->b[lo].data + (a - s->b[lo].addr), 4);
    return 1;
}
/* nilai tampak seperti bilangan pecahan wajar (bukan bilangan bulat kecil atau penunjuk) */
static int float_like(uint32_t v, float *f) {
    memcpy(f, &v, 4);
    return v > 0x00800000u && v < 0x4B000000u;   /* sekitar 1e-38 .. 8e6, positif */
}
enum { M_DEC1, M_DOWN, M_UP, M_SAME };
static int match(int mode, uint32_t old_v, uint32_t new_v) {
    if (mode == M_SAME) return old_v == new_v;
    if (old_v == new_v) return 0;
    float fo, fn;
    if (float_like(old_v, &fo) && float_like(new_v, &fn)) return mode == M_DOWN ? fn < fo : fn > fo;
    return mode == M_DOWN ? (int32_t)new_v < (int32_t)old_v : (int32_t)new_v > (int32_t)old_v;
}

#define CAND_MAX 6000000u
static int down_key[4];

static void filter(int mode) {
    unsigned out = 0;
    if (stage == 2) {   /* stage 1 = rekaman dasar; calon pertama dari seluruh rekaman */
        uint32_t *nc = malloc(sizeof(uint32_t) * CAND_MAX);
        int over = 0;
        for (unsigned i = 0; nc && i < cur.n; i++) {
            const Blk *b = &cur.b[i];
            for (uint32_t k = 0; k + 4 <= b->len; k += 4) {
                uint32_t o, n2;
                if (!word_at(&prev, b->addr + k, &o)) continue;
                memcpy(&n2, b->data + k, 4);
                if (!match(mode, o, n2)) continue;
                if (out < CAND_MAX) nc[out++] = b->addr + k; else over = 1;
            }
        }
        if (over) fprintf(stderr, "[scan] terlalu banyak kandidat (>%u): ulangi saat game lebih tenang\n", CAND_MAX);
        free(cand); cand = nc;
    } else {
        for (unsigned i = 0; i < ncand; i++) {
            uint32_t o, n2;
            if (word_at(&prev, cand[i], &o) && word_at(&cur, cand[i], &n2) && match(mode, o, n2)) cand[out++] = cand[i];
        }
    }
    ncand = cand ? out : 0;
    static const char *const label[] = { "turun 1", "turun", "naik", "sama" };
    fprintf(stderr, "[scan] tahap %u (%s): %u kandidat\n", stage, label[mode], ncand);
    for (unsigned i = 0; i < ncand && i < 60; i++) {
        uint32_t v = 0; float f;
        word_at(&cur, cand[i], &v); memcpy(&f, &v, 4);
        fprintf(stderr, "[scan]   0x%08X = %u / %g\n", cand[i], v, (double)f);
    }
}

void hle_scan_poll(uint32_t buttons) {
    /* Vita: select = 0x1, L3 = 0x2, R3 = 0x4, start = 0x8, L = 0x100, R = 0x200 */
    static const uint32_t combo[4] = { 0x0003, 0x0101, 0x0201, 0x0009 };
    int pressed = -1;
    for (int m = 0; m < 4; m++) {
        const uint32_t mask = 0x030F;   /* select, L3, R3, start, L, R */
        const int down = (buttons & mask) == combo[m];
        if (down && !down_key[m]) pressed = m;
        down_key[m] = down;
    }
    if (pressed < 0) return;
    take();
    stage++;
    if (stage == 1) {
        fprintf(stderr, "[scan] rekaman dasar: %u blok, %zu MB\n", cur.n, cur.bytes >> 20);
    } else if (pressed == 0) {
        /* mode lama: penghitung bulat yang turun tepat 1 (byte) */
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
        fprintf(stderr, "[scan] tahap %u (byte turun 1): %u kandidat\n", stage, ncand);
        for (unsigned i = 0; i < ncand && i < 80; i++)
            fprintf(stderr, "[scan]   0x%08X = %d\n", cand[i], value_at(&cur, cand[i]));
    } else {
        filter(pressed == 1 ? M_DOWN : pressed == 2 ? M_UP : M_SAME);
    }
    snap_free(&prev);
    prev = cur; memset(&cur, 0, sizeof cur);
}
