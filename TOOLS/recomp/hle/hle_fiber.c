/* hle_fiber.c — pengganti 5 primitif perpindahan konteks libfiber (SceFiber, LLE) yang mengganti SP secara langsung.
   Perilaku guest (dibaca dari libfiber.elf, terverifikasi):
     fn_80508098(buf)        simpan {sp, r4-r11, lr, d8-d15, fpscr} ke buf, return 0 (setjmp)
     fn_805080B0(buf)        muat konteks buf, gabung FPSCR (bit 0xF80000FF dari FPSCR saat ini), lalu lanjut ke
                             lr tersimpan dengan r0=r1=r2=r3=0xDEADBEEF dan d0-d3,d16-d31 = pola racun (longjmp)
     fn_805080E4(buf, flag)  sama dengan B0, plus *flag = 0x5A5A5A5A (dmb) setelah stack lama tidak dipakai
     fn_80508000(desc)       fiber baru: desc{+0 entry,+4 a0,+8 a1,+C sp,+10 dst,+14 src}: *(u64*)dst = *(u64*)src,
                             sp = desc.sp, panggil entry(a0,a1); saat entry kembali → r0 = 1 → fn_80508148
     fn_80508064(desc)       sama dengan 000, plus *desc[+0x18] = 0x5A5A5A5A (dmb) sebelum entry
   Model host: setiap konteks fiber = coroutine host (coro.h, stack host sendiri, CPU guest sendiri).
   Titik simpan dibungkus setjmp di frame pemanggil (armrecomp --setjmp); restore = pindah coroutine + longjmp. */
#define _GNU_SOURCE
#include "recomp_funcs.h"
#include "coro.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>

#define POISON 0xDEADBEEFu

typedef struct Coro {
    coro_ctx uc;
    CPU *cpu;
    jmp_buf *pending;          /* longjmp yang harus dijalankan saat coroutine ini dilanjutkan */
    uint32_t pending_flag;     /* alamat guest untuk ditulis 0x5A5A5A5A setelah perpindahan (0 = tidak ada) */
    /* untuk fiber baru */
    uint32_t entry, a0, a1, dst, src, rel_flag;
} Coro;

typedef struct { uint32_t buf; Coro *co; CPU *cpu; jmp_buf jb; } SaveSlot;
#define MAX_SLOTS 4096
static SaveSlot slots[MAX_SLOTS];
static pthread_mutex_t slot_lock = PTHREAD_MUTEX_INITIALIZER;
static __thread Coro *tls_coro;
extern void hle_set_current_cpu(CPU *c);   /* hle_kernel.c */

static Coro *cur_coro(CPU *c) {
    if (!tls_coro) { tls_coro = calloc(1, sizeof(Coro)); tls_coro->cpu = c; }
    return tls_coro;
}
static SaveSlot *slot_for(uint32_t buf, int create) {
    pthread_mutex_lock(&slot_lock);
    SaveSlot *freeone = NULL;
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (slots[i].buf == buf) { pthread_mutex_unlock(&slot_lock); return &slots[i]; }
        if (!slots[i].buf && !freeone) freeone = &slots[i];
    }
    if (create && freeone) { freeone->buf = buf; pthread_mutex_unlock(&slot_lock); return freeone; }
    pthread_mutex_unlock(&slot_lock);
    if (create) { fprintf(stderr, "fiber: slot konteks habis\n"); abort(); }
    return NULL;
}

/* dipanggil pembungkus setjmp sebelum f_80508098: daftarkan buf (c->r[0]) → coroutine & CPU saat ini */
jmp_buf *fiber_save_slot(CPU *c) {
    SaveSlot *s = slot_for(c->r[0], 1);
    s->co = cur_coro(c);
    s->cpu = c;
    return &s->jb;
}

/* fn_80508098: tulis konteks ke buf dengan tata letak yang sama seperti guest, return 0 */
void f_80508098(CPU *c) {
    uint32_t b = c->r[0];
    ST32(b, c->r[13]);
    for (int i = 0; i < 8; i++) ST32(b + 4 + 4 * i, c->r[4 + i]);
    ST32(b + 36, c->r[14]);
    for (int i = 0; i < 16; i++) ST32(b + 40 + 4 * i, c->s[16 + i]);      /* d8-d15 = s16-s31 */
    ST32(b + 104, FPSCR_GET(c));
    c->r[0] = 0;
}

static void poison_volatile(CPU *c, uint32_t d0lo, uint32_t d0hi) {
    c->r[0] = c->r[1] = c->r[2] = c->r[3] = POISON;
    for (int d = 0; d < 32; d++) {
        if (d >= 8 && d <= 15) continue;                      /* d8-d15 tidak disentuh */
        if (d >= 4 && d <= 7) continue;                       /* q2,q3 = d4-d7: di guest q2/q3 ikut diisi */
        c->s[2 * d] = d0lo; c->s[2 * d + 1] = d0hi;
    }
    for (int d = 4; d <= 7; d++) { c->s[2 * d] = d0lo; c->s[2 * d + 1] = d0hi; }
}

/* setelah coroutine dilanjutkan: tulis flag rilis (bila ada) lalu longjmp ke titik simpan tujuan */
static void do_pending(Coro *me) {
    tls_coro = me;
    hle_set_current_cpu(me->cpu);
    if (me->pending_flag) { __atomic_thread_fence(__ATOMIC_SEQ_CST); ST32(me->pending_flag, 0x5A5A5A5Au); me->pending_flag = 0; }
    if (me->pending) { jmp_buf *j = me->pending; me->pending = NULL; longjmp(*j, 1); }
}

static void restore(CPU *c, uint32_t buf, uint32_t flag) {
    SaveSlot *s = slot_for(buf, 0);
    if (!s) { fprintf(stderr, "fiber: restore ke konteks tak dikenal 0x%08X\n", buf); abort(); }
    CPU *t = s->cpu;
    t->r[13] = LD32(buf);
    for (int i = 0; i < 8; i++) t->r[4 + i] = LD32(buf + 4 + 4 * i);
    t->r[14] = LD32(buf + 36);
    for (int i = 0; i < 16; i++) t->s[16 + i] = LD32(buf + 40 + 4 * i);
    uint32_t saved = LD32(buf + 104), curf = FPSCR_GET(c);
    FPSCR_SET(t, (saved & ~0xF80000FFu) | (curf & 0xF80000FFu));
    poison_volatile(t, LD32(0x80508124u), LD32(0x80508128u));
    Coro *me = cur_coro(c), *to = s->co;
    to->pending = &s->jb;
    if (to == me) { if (flag) { __atomic_thread_fence(__ATOMIC_SEQ_CST); ST32(flag, 0x5A5A5A5Au); } do_pending(me); }
    to->pending_flag = flag;
    coro_switch(&me->uc, &to->uc);
    do_pending(me);
}
void f_805080B0(CPU *c) { restore(c, c->r[0], 0); }
void f_805080E4(CPU *c) { restore(c, c->r[0], c->r[1]); }

static void fiber_tramp(void) {
    Coro *me = tls_coro;           /* diset oleh start sebelum coro_switch */
    CPU *nc = me->cpu;
    hle_set_current_cpu(nc);
    ST32(me->dst, LD32(me->src)); ST32(me->dst + 4, LD32(me->src + 4));
    if (me->rel_flag) { __atomic_thread_fence(__ATOMIC_SEQ_CST); ST32(me->rel_flag, 0x5A5A5A5Au); }
    nc->r[0] = me->a0; nc->r[1] = me->a1;
    nc->r[14] = 0x8050805Du;
    call_indirect(nc, me->entry);
    nc->r[0] = 1;
    f_80508148(nc);                /* keluar fiber: memindahkan ke konteks lain, tidak kembali */
    fprintf(stderr, "fiber: fn_80508148 kembali\n"); abort();
}

/* Coroutine per stack guest fiber. Fiber baru di stack yang sama menimpa stack guest lama, jadi coroutine lama
   tidak mungkin dilanjutkan lagi dan stack host-nya dibebaskan (tanpa ini tiap start menambah satu stack). */
#define MAX_LIVE 2048
static struct { uint32_t gsp; Coro *co; } live[MAX_LIVE];
static unsigned live_count, live_peak_logged;

static void track(uint32_t gsp, Coro *n, const Coro *me) {
    Coro *old = NULL;
    pthread_mutex_lock(&slot_lock);
    int at = -1;
    for (int i = 0; i < MAX_LIVE; i++) {
        if (live[i].co && live[i].gsp == gsp) { at = i; break; }
        if (!live[i].co && at < 0) at = i;
    }
    if (at >= 0) {
        if (live[at].co && live[at].gsp == gsp) old = live[at].co; else live_count++;
        live[at].gsp = gsp; live[at].co = n;
    }
    if (old == me) old = NULL;   /* sedang berjalan di stack itu sendiri: jangan dibebaskan */
    if (old) for (int i = 0; i < MAX_SLOTS; i++) if (slots[i].co == old) { slots[i].buf = 0; slots[i].co = NULL; }
    const unsigned count = live_count;
    const int report = count >= live_peak_logged + 32;
    if (report) live_peak_logged = count;
    pthread_mutex_unlock(&slot_lock);
    if (old) { coro_free(&old->uc); free(old->cpu); free(old); }
    if (report) fprintf(stderr, "fiber: %u stack aktif\n", count);
}

static void start(CPU *c, uint32_t desc, int with_flag) {
    Coro *me = cur_coro(c);
    Coro *n = calloc(1, sizeof(Coro));
    CPU *nc = calloc(1, sizeof(CPU));
    memcpy(nc->s, c->s, sizeof nc->s);
    nc->fpscr = c->fpscr; nc->fN = c->fN; nc->fZ = c->fZ; nc->fC = c->fC; nc->fV = c->fV;
    poison_volatile(nc, LD32(0x80508124u), LD32(0x80508128u));
    nc->r[2] = nc->r[3] = POISON;
    nc->r[13] = LD32(desc + 0xC);
    n->cpu = nc;
    n->entry = LD32(desc); n->a0 = LD32(desc + 4); n->a1 = LD32(desc + 8);
    n->dst = LD32(desc + 0x10); n->src = LD32(desc + 0x14);
    n->rel_flag = with_flag ? LD32(desc + 0x18) : 0;
    track(nc->r[13], n, me);
    coro_make(&n->uc, fiber_tramp);
    tls_coro = n;
    coro_switch(&me->uc, &n->uc);
    do_pending(me);
}
void f_80508000(CPU *c) { start(c, c->r[0], 0); }
void f_80508064(CPU *c) { start(c, c->r[0], 1); }
