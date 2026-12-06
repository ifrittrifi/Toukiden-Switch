/* hle_focus.c — cheat gauge Focus (stamina): pengali regen dan regen tanpa jeda.
   Hasil riset dump memori [T temuan, D belum diuji tulis]: objek kelas vtable 0x818D2774 (satu instance), Focus sekarang
   = float di +0x11C (skala 0..1000), maks di +0x118 dan +0x120 (1000).                                             [D]
   Tiap panggilan tick: bila Focus turun (dipakai), tidak diubah; bila naik (regen bawaan) ditambah (pengali-1) * kenaikan;
   bila belum penuh, ditambah rate * detik, juga saat Focus sedang terpakai. Nilai dibatasi ke [0, maks].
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
static uint32_t obj;
static float prev; static int have_prev;
static uint64_t last_us, next_scan_us;
static int logged, nlog; static uint64_t log_us;

static float ldf(uint32_t a) { uint32_t w = LD32(a); float f; memcpy(&f, &w, 4); return f; }
static void stf(uint32_t a, float f) { uint32_t w; memcpy(&w, &f, 4); ST32(a, w); }

static void scan_cb(uint32_t user, uint32_t size, void *arg) {
    uint32_t *found = arg;
    if (*found || size < 0x200 || size > (200u << 20)) return;
    const uint32_t *w = (const uint32_t *)(MEM + user);
    for (uint32_t i = 0; i < size / 4; i++)
        if (w[i] == VTABLE) { *found = user + i * 4; return; }
}

void hle_focus_tick(void) {
    if (f_mult < -0.5f) {
        const char *m = getenv("SENRAN_FOCUS_MULT"), *r = getenv("SENRAN_FOCUS_RATE");
        f_mult = m ? (float)atof(m) : 0.0f; f_rate = r ? (float)atof(r) : 0.0f;
    }
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t us = (uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000;
    if (obj && LD32(obj) != VTABLE) { obj = 0; have_prev = 0; }
    if (!obj) {
        if (us < next_scan_us) return;
        next_scan_us = us + 3000000u;   /* belum ada objek (mis. di menu): coba lagi tiap 3 detik */
        uint32_t found = 0;
        gheap_each_used(&g_heap, scan_cb, &found);
        if (!found) return;
        obj = found; have_prev = 0;
        if (logged < 8) { logged++; fprintf(stderr, "[focus] objek di 0x%08X sekarang=%g maks=%g\n", obj, ldf(obj + OFS_CUR), ldf(obj + OFS_MAX)); }
    }
    float cur = ldf(obj + OFS_CUR), max = ldf(obj + OFS_MAX);
    if (!(max > 1.0f && max < 100000.0f) || !(cur >= 0.0f && cur <= max * 1.001f)) { have_prev = 0; last_us = us; return; }
    float dt = last_us ? (float)(us - last_us) / 1e6f : 0.0f; last_us = us;
    if (dt > 0.25f) dt = 0.25f;   /* setelah tersendat jangan melonjak */
    if (have_prev && dt > 0.0f) {
        float add = 0.0f;
        if (cur > prev) add = (f_mult > 1.0f ? (f_mult - 1.0f) * (cur - prev) : 0.0f);
        if (cur < max && f_rate > 0.0f) add += f_rate * dt;   /* tetap berlaku walau Focus sedang terpakai */
        float read = cur;
        if (add > 0.0f) { cur += add; if (cur > max) cur = max; stf(obj + OFS_CUR, cur); }
        if (nlog < 60 && us - log_us > 500000u) {   /* bukti uji: nilai dibaca game, ditambah, ditulis; baris berikutnya menunjukkan apakah ditimpa */
            nlog++; log_us = us;
            fprintf(stderr, "[focus] baca=%g sebelumnya(ditulis)=%g tambah=%g tulis=%g maks=%g\n", read, prev, add, cur, max);
        }
    }
    prev = cur; have_prev = 1;
}
