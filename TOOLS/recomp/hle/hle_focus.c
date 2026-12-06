/* hle_focus.c — cheat gauge Focus (stamina): pengali regen dan regen tanpa jeda.
   Hasil riset dump memori [T temuan, D belum diuji tulis]: objek kelas vtable 0x818D2774 (satu instance), Focus sekarang
   = float di +0x11C (skala 0..1000), maks di +0x118 dan +0x120 (1000).                                             [D]
   Tiap panggilan tick: bila Focus turun (dipakai), tidak diubah; bila naik (regen bawaan) ditambah (pengali-1) * kenaikan;
   bila belum penuh, ditambah rate * detik, juga saat Focus sedang terpakai; no_delay: regen mengikuti kurva bawaan tanpa jeda. Nilai dibatasi ke [0, maks].
   Objek dicari lewat vtable di heap, dicek ulang kalau vtable atau nilainya tidak masuk akal.
   config.ini: focus_regen_multiplier (false|angka>1), focus_regen_per_second (false|angka, skala 0..1000). */
#include "recomp_funcs.h"
#include "hle_util.h"
#include "guest_heap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define VTABLE 0x818D2774u
#define OFS_CUR 0x11Cu
#define OFS_MAX 0x118u

static float f_mult = -1.0f, f_rate = -1.0f;
static int f_nodelay;
static uint32_t obj;
static float prev; static int have_prev;
static uint64_t last_us, next_scan_us;
static float regen_t;   /* detik sejak regen dimulai (di-reset tiap Focus terpakai atau penuh) */
/* Kurva regen bawaan game, diukur dari log: tambahan Focus per frame terhadap detik sejak regen dimulai (naik makin cepat). */
static const float regen_curve[][2] = {
    {0.00f, 1.260f}, {0.24f, 1.440f}, {0.47f, 1.620f}, {0.74f, 1.826f}, {0.97f, 1.980f}, {1.20f, 2.160f}, {1.47f, 2.888f},
    {1.73f, 3.615f}, {1.97f, 4.252f}, {2.24f, 4.979f}, {2.48f, 5.616f}, {2.71f, 6.253f}, {2.93f, 6.889f}, {3.14f, 7.435f},
    {3.37f, 8.072f}, {3.61f, 8.708f}, {3.74f, 9.072f} };
static float curve_at(float t) {
    const int n = (int)(sizeof regen_curve / sizeof regen_curve[0]);
    if (t <= regen_curve[0][0]) return regen_curve[0][1];
    for (int i = 1; i < n; i++)
        if (t <= regen_curve[i][0]) {
            const float a = regen_curve[i - 1][0], b = regen_curve[i][0];
            return regen_curve[i - 1][1] + (regen_curve[i][1] - regen_curve[i - 1][1]) * (t - a) / (b - a);
        }
    return regen_curve[n - 1][1];   /* sesudah ujung kurva: tetap di kecepatan terakhir */
}
static uint64_t bad_us; static int logged;

static float ldf(uint32_t a) { uint32_t w = LD32(a); float f; memcpy(&f, &w, 4); return f; }
static void stf(uint32_t a, float f) { uint32_t w; memcpy(&w, &f, 4); ST32(a, w); }

typedef struct { uint32_t addr[16]; int n; } Found;
static void scan_cb(uint32_t user, uint32_t size, void *arg) {
    Found *f = arg;
    if (size < 0x200 || size > (200u << 20)) return;
    const uint32_t *w = (const uint32_t *)(MEM + user);
    for (uint32_t i = 0; i < size / 4 && f->n < 16; i++)
        if (w[i] == VTABLE) f->addr[f->n++] = user + i * 4;
}
static int valid(uint32_t o, float *cur, float *max) {
    *cur = ldf(o + OFS_CUR); *max = ldf(o + OFS_MAX);
    return LD32(o) == VTABLE && *max > 1.0f && *max < 100000.0f && *cur >= 0.0f && *cur <= *max * 1.001f;
}

void hle_focus_tick(void) {
    if (f_mult < -0.5f) {
        const char *m = getenv("SENRAN_FOCUS_MULT"), *r = getenv("SENRAN_FOCUS_RATE");
        f_mult = m ? (float)atof(m) : 0.0f; f_rate = r ? (float)atof(r) : 0.0f; f_nodelay = getenv("SENRAN_FOCUS_NODELAY") != NULL;
    }
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t us = (uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000;
    float cur = 0, max = 0;
    if (obj && !valid(obj, &cur, &max)) {   /* dilepas/belum terisi: setelah 1 detik cari instance lain */
        if (!bad_us) bad_us = us;
        if (us - bad_us < 1000000u) { last_us = us; return; }
        obj = 0; have_prev = 0; bad_us = 0;
    } else bad_us = 0;
    if (!obj) {
        if (us < next_scan_us) return;
        next_scan_us = us + 4000000u;   /* belum ada objek yang terisi (mis. di menu): coba lagi tiap 4 detik */
        Found f; f.n = 0;
        gheap_each_used(&g_heap, scan_cb, &f);
        for (int i = 0; i < f.n; i++)
            if (valid(f.addr[i], &cur, &max)) { obj = f.addr[i]; break; }
        if ((obj && logged < 8) || (!obj && logged < 3)) { logged++; fprintf(stderr, "[focus] cari: %d instance, terpilih 0x%08X sekarang=%g maks=%g\n", f.n, obj, cur, max); }
        if (!obj) return;
        have_prev = 0; last_us = us;
    }
    float dt = last_us ? (float)(us - last_us) / 1e6f : 0.0f; last_us = us;
    if (dt > 0.25f) dt = 0.25f;   /* setelah tersendat jangan melonjak */
    if (have_prev && dt > 0.0f) {
        float add = 0.0f;
        const float delta = cur - prev;
        if (delta < -0.01f || cur >= max) regen_t = 0.0f;   /* dipakai atau penuh: kurva regen mulai dari awal */
        else if (f_nodelay && delta <= 15.0f) {
            /* tanpa jeda: tiap frame tidak terpakai langsung ditambah sesuai kurva regen bawaan (x pengali bila ada); tambahan bawaan game ditimpa */
            const float target = prev + curve_at(regen_t) * (f_mult > 1.0f ? f_mult : 1.0f);
            add = target - cur;
            regen_t += dt;
        } else if (delta > 0.0f && f_mult > 1.0f) add = (f_mult - 1.0f) * delta;
        if (cur < max && f_rate > 0.0f) add += f_rate * dt;   /* tetap berlaku walau Focus sedang terpakai */
        if (add != 0.0f) { cur += add; if (cur > max) cur = max; if (cur < 0.0f) cur = 0.0f; stf(obj + OFS_CUR, cur); }
    }
    prev = cur; have_prev = 1;
}

