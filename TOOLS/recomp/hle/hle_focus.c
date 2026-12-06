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
static int f_nodelay;
static uint32_t obj;
static float prev; static int have_prev;
static uint64_t last_us, next_scan_us;
static float learned;   /* kecepatan regen bawaan (Focus/detik) yang diamati */
static uint64_t bad_us; static int last_sign; static int logged, nlog; static uint64_t log_us;

static int hle_focus_trace_on(void) { static int on = -1; if (on < 0) on = getenv("SENRAN_FOCUS_MULT") || getenv("SENRAN_FOCUS_RATE") || getenv("SENRAN_FOCUS_NODELAY"); return on; }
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
        if (cur > prev) {
            float obs = (cur - prev) / dt;   /* regen bawaan: belajar kecepatannya (lonjakan besar seperti item diabaikan) */
            if (obs < max * 0.5f) learned = learned > 0.0f ? 0.9f * learned + 0.1f * obs : obs;
            if (f_mult > 1.0f) add = (f_mult - 1.0f) * (cur - prev);
        } else if (cur == prev && cur < max && f_nodelay && learned > 0.0f)
            add = learned * (f_mult > 1.0f ? f_mult : 1.0f) * dt;   /* focus_regen_no_delay: tidak sedang terpakai -> langsung terisi sebesar regen bawaan (x pengali bila ada) */
        if (cur < max && f_rate > 0.0f) add += f_rate * dt;   /* tetap berlaku walau Focus sedang terpakai */
        float read = cur;
        /* bukti uji: catat tiap perubahan nilai Focus (turun = dipakai, naik = regen) beserta waktunya; paling sering tiap 100 ms, maks 1000 baris */
        int sign = read > prev + 0.01f ? 1 : read < prev - 0.01f ? -1 : 0;
        if (nlog < 1000 && sign && (sign != last_sign || us - log_us >= 100000u)) {
            nlog++; log_us = us; last_sign = sign;
            fprintf(stderr, "[focus] t=%llu ms Focus %g -> %g (%s %g, dt=%.0f ms) tambah-cheat=%g\n", (unsigned long long)(us / 1000), prev, read,
                    read > prev ? "naik" : "turun", read - prev, dt * 1000.0f, add);
        }
        if (add > 0.0f) { cur += add; if (cur > max) cur = max; stf(obj + OFS_CUR, cur); }
    }
    prev = cur; have_prev = 1;
}

/* Diagnostik: kait di awal fungsi 0x811B0B10 (tambah nilai ke gauge dengan batas [0, maks], r0 = objek, s0 = jumlah).
   Mencatat siapa yang menambah Focus dan seberapa sering, untuk menemukan kode regen dan penghitung jedanya (maks 6 baris per pemanggil). */
typedef struct { uint32_t lr; int n; uint64_t last_us; } Caller;
static Caller callers[16]; static int ncallers;
void hle_focus_trace(CPU *c) {
    static unsigned total; if (hle_focus_trace_on() && total++ == 0) fprintf(stderr, "[focus] kait tambah-gauge aktif\n");
    if (!obj || c->r[0] != obj || !hle_focus_trace_on()) return;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t us = (uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000;
    const uint32_t lr = c->r[14] & ~1u;
    Caller *k = NULL;
    for (int i = 0; i < ncallers; i++) if (callers[i].lr == lr) k = &callers[i];
    if (!k && ncallers < 16) { k = &callers[ncallers++]; k->lr = lr; }
    if (!k) return;
    float d; memcpy(&d, &c->s[0], 4);
    if (k->n < 6) {
        fprintf(stderr, "[focus] tambah dari 0x%08X: delta=%g Focus=%g selang=%lld ms (panggilan ke-%d)\n", lr, d, ldf(obj + OFS_CUR),
                k->last_us ? (long long)((us - k->last_us) / 1000) : -1LL, k->n + 1);
    }
    k->n++; k->last_us = us;
}
