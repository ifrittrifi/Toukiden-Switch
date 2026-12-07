/* hle_kernel.c — SceLibKernel / SceThreadmgr / SceSysmem: thread, sinkronisasi, memori blok, waktu.
   Signature dari vitasdk/vita-headers (psp2/kernel/...). Argumen ke-5 dst. diambil dari stack guest.
   Thread guest = pthread host, masing-masing punya CPU dan stack guest sendiri. */
#include "recomp_funcs.h"
#include "recomp_vars.h"
#include "guest_heap.h"
#include "hle_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
static int trace_kernel(void) { static int t = -1; if (__builtin_expect(t < 0, 0)) t = getenv("SENRAN_TRACE_KERNEL") != NULL; return t; }   /* getenv sekali saja */

#define ERR_UNKNOWN_UID        0x80028001u
#define ERR_WAIT_TIMEOUT       0x80028005u
#define ERR_WAIT_CANCEL        0x80028007u
#define ERR_EVF_COND           0x800280E3u
#define ERR_MUTEX_FAILED_TO_OWN 0x80028145u
#define ERR_LW_MUTEX_FAILED_TO_OWN 0x80028185u

/* ------------------------------------------------------------- objek kernel (UID) */
enum { K_FREE, K_THREAD, K_MUTEX, K_EVF, K_MEMBLOCK, K_LWMUTEX, K_LWCOND, K_SEMA, K_COND, K_MSGPIPE };
typedef struct KObj {
    int type;
    char name[32];
    pthread_mutex_t m;
    pthread_cond_t cv;
    /* mutex / lwmutex (rekursif) */
    pthread_t owner; int count, owned, recursive;
    /* event flag */
    uint32_t bits; int cancel_gen;
    /* lwcond */
    uint32_t lwmutex_work; uint64_t signal_gen; int waiters;
    int lw_pending;            /* sinyal lwcond yang belum diambil penunggu */
    /* semaphore (count = nilai sekarang), cond (cond_mutex = UID mutex), message pipe (cincin byte) */
    int sem_max, deleted; uint32_t cond_mutex;
    uint8_t *pipe; uint32_t pipe_cap, pipe_head, pipe_used;
    /* memblock */
    uint32_t base, size;
    /* thread */
    uint32_t entry, stack_base, stack_size, exit_status; int started, finished; pthread_t th; CPU *cpu;
    uint32_t arglen, argp;
    uint8_t *argcopy;          /* salinan blok argumen saat sceKernelStartThread (sinkron, seperti kernel Vita) */
    int32_t prio, affinity; uint32_t attr;
    int signal_pending;        /* sceKernelSendSignal/WaitSignal */
    uint32_t tls_area;         /* area TLS guest (256 slot x 4 byte) */
    uint32_t tp_area;          /* blok TPIDRURO */
} KObj;

#define MAX_K 4096
static KObj kobj[MAX_K];
static pthread_mutex_t k_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t uid_of(int i) { return 0x40010000u + (uint32_t)i * 2 + 1; }
static int idx_of(uint32_t uid) { if ((uid & 1) == 0 || uid < 0x40010000u) return -1; int i = (int)((uid - 0x40010001u) / 2); return i < MAX_K ? i : -1; }
static KObj *kget(uint32_t uid, int type) { int i = idx_of(uid); if (i < 0 || kobj[i].type != type) return NULL; return &kobj[i]; }
static int kalloc(int type, const char *name) {
    pthread_mutex_lock(&k_lock);
    for (int i = 1; i < MAX_K; i++) if (kobj[i].type == K_FREE) {
        memset(&kobj[i], 0, sizeof kobj[i]);
        kobj[i].type = type;
        if (name) strncpy(kobj[i].name, name, 31);
        pthread_mutexattr_t a; pthread_mutexattr_init(&a);
        pthread_mutex_init(&kobj[i].m, &a); pthread_cond_init(&kobj[i].cv, NULL);
        pthread_mutex_unlock(&k_lock);
        return i;
    }
    pthread_mutex_unlock(&k_lock);
    fprintf(stderr, "kernel: tabel objek penuh\n"); abort();
}
static void kfree(KObj *o) { pthread_mutex_destroy(&o->m); pthread_cond_destroy(&o->cv); o->type = K_FREE; }

/* timeout guest: pointer ke SceUInt32 mikrodetik (NULL = tak terbatas). Sisa waktu ditulis balik. */
static int timed_wait(KObj *o, uint32_t ptmo, struct timespec *dl, int *have_dl) {
    if (!ptmo) { pthread_cond_wait(&o->cv, &o->m); return 0; }
    if (!*have_dl) {
        uint32_t us = LD32(ptmo);
        clock_gettime(CLOCK_REALTIME, dl);
        dl->tv_sec += us / 1000000; dl->tv_nsec += (long)(us % 1000000) * 1000;
        if (dl->tv_nsec >= 1000000000L) { dl->tv_sec++; dl->tv_nsec -= 1000000000L; }
        *have_dl = 1;
    }
    int r = pthread_cond_timedwait(&o->cv, &o->m, dl);
    return r == ETIMEDOUT;
}
static void write_remaining(uint32_t ptmo, struct timespec *dl, int have_dl) {
    if (!ptmo || !have_dl) return;
    struct timespec now; clock_gettime(CLOCK_REALTIME, &now);
    int64_t us = (int64_t)(dl->tv_sec - now.tv_sec) * 1000000 + (dl->tv_nsec - now.tv_nsec) / 1000;
    ST32(ptmo, us > 0 ? (uint32_t)us : 0);
}

/* ------------------------------------------------------------- mutex rekursif umum */
static uint32_t mtx_lock(KObj *o, int cnt, uint32_t ptmo, uint32_t err_own) {
    struct timespec dl; int hd = 0;
    pthread_mutex_lock(&o->m);
    pthread_t me = pthread_self();
    if (o->owned && pthread_equal(o->owner, me)) {
        if (!o->recursive) { pthread_mutex_unlock(&o->m); return err_own; }
        o->count += cnt; pthread_mutex_unlock(&o->m); return 0;
    }
    while (o->owned) {
        if (timed_wait(o, ptmo, &dl, &hd)) { write_remaining(ptmo, &dl, hd); pthread_mutex_unlock(&o->m); return ERR_WAIT_TIMEOUT; }
    }
    o->owned = 1; o->owner = me; o->count = cnt;
    write_remaining(ptmo, &dl, hd);
    pthread_mutex_unlock(&o->m);
    return 0;
}
static uint32_t mtx_trylock(KObj *o, int cnt, uint32_t err) {
    pthread_mutex_lock(&o->m);
    pthread_t me = pthread_self();
    uint32_t r = 0;
    if (o->owned && pthread_equal(o->owner, me) && o->recursive) o->count += cnt;
    else if (o->owned) r = err;
    else { o->owned = 1; o->owner = me; o->count = cnt; }
    pthread_mutex_unlock(&o->m);
    return r;
}
static uint32_t mtx_unlock(KObj *o, int cnt) {
    pthread_mutex_lock(&o->m);
    if (!o->owned || !pthread_equal(o->owner, pthread_self())) { pthread_mutex_unlock(&o->m); return 0x80028146u; /* SCE_KERNEL_ERROR_MUTEX_NOT_OWNED */ }
    o->count -= cnt;
    if (o->count <= 0) { o->owned = 0; o->count = 0; pthread_cond_broadcast(&o->cv); }
    pthread_mutex_unlock(&o->m);
    return 0;
}

/* LwMutex/LwCond: work area guest (32 byte) menyimpan magic + indeks objek host */
#define LW_MAGIC 0x4C574D58u
static KObj *lw_get(uint32_t work, int type) {
    if (LD32(work) != LW_MAGIC) return NULL;
    int i = (int)LD32(work + 4);
    if (i <= 0 || i >= MAX_K || kobj[i].type != type) return NULL;
    return &kobj[i];
}

/* attr mutex Vita: SCE_KERNEL_MUTEX_ATTR_RECURSIVE = 0x02 (vita-headers threadmgr.h) */
void hlen_sceKernelCreateLwMutex(CPU *c) {  /* sceKernelCreateLwMutex(work, name, attr, initCount, opt) */
    int i = kalloc(K_LWMUTEX, GSTR(c->r[1]));
    kobj[i].recursive = (c->r[2] & 2) != 0;
    if ((int32_t)c->r[3] > 0) { kobj[i].owned = 1; kobj[i].owner = pthread_self(); kobj[i].count = (int)c->r[3]; }
    ST32(c->r[0], LW_MAGIC); ST32(c->r[0] + 4, (uint32_t)i);
    c->r[0] = 0;
}
/* SceKernelLwMutexInfo 0x40 byte (vita-headers lw_mutex.h); init_count & num_wait_threads tidak dilacak (0) */
void hlen_sceKernelGetLwMutexInfo(CPU *c) {  /* sceKernelGetLwMutexInfo(work, info) */
    uint32_t work = c->r[0], info = c->r[1];
    KObj *o = work ? lw_get(work, K_LWMUTEX) : NULL;
    if (!o || !info) { fprintf(stderr, "GetLwMutexInfo: argumen tak dikenal r0=%08X r1=%08X\n", work, info); c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m);
    int owned = o->owned, count = o->count; pthread_t owner = o->owner;
    pthread_mutex_unlock(&o->m);
    uint32_t owner_id = 0;
    for (int i = 1; owned && i < MAX_K; i++)
        if (kobj[i].type == K_THREAD && kobj[i].started && !kobj[i].finished && pthread_equal(kobj[i].th, owner)) { owner_id = uid_of(i); break; }
    uint32_t v[16] = { 0x40, uid_of((int)(o - kobj)) };
    memcpy(&v[2], o->name, 32);
    v[10] = o->recursive ? 2 : 0; v[11] = work; v[13] = (uint32_t)count; v[14] = owner_id;
    uint32_t n = LD32(info); if (n > 0x40) n = 0x40;
    for (uint32_t off = 4; off + 4 <= n; off += 4) ST32(info + off, v[off / 4]);
    c->r[0] = 0;
}
void hlen_sceKernelDeleteLwMutex(CPU *c) {  /* sceKernelDeleteLwMutex(work) */
    KObj *o = lw_get(c->r[0], K_LWMUTEX); if (o) kfree(o); ST32(c->r[0], 0); c->r[0] = 0;
}
static void lwlock(CPU *c) { KObj *o = lw_get(c->r[0], K_LWMUTEX); c->r[0] = o ? mtx_lock(o, (int)c->r[1], c->r[2], ERR_LW_MUTEX_FAILED_TO_OWN) : ERR_UNKNOWN_UID; }
void hlen_sceKernelLockLwMutex(CPU *c) { lwlock(c); }  /* sceKernelLockLwMutex */
void hlen_sceKernelLockLwMutexCB(CPU *c) { lwlock(c); }  /* sceKernelLockLwMutexCB */
void hlen_sceKernelUnlockLwMutex(CPU *c) { KObj *o = lw_get(c->r[0], K_LWMUTEX); c->r[0] = o ? mtx_unlock(o, (int)c->r[1]) : ERR_UNKNOWN_UID; } /* sceKernelUnlockLwMutex */

/* Mutex UID */
void hlen_sceKernelCreateMutex(CPU *c) {  /* sceKernelCreateMutex(name, attr, initCount, opt) */
    int i = kalloc(K_MUTEX, GSTR(c->r[0]));
    kobj[i].recursive = (c->r[1] & 2) != 0;
    if ((int32_t)c->r[2] > 0) { kobj[i].owned = 1; kobj[i].owner = pthread_self(); kobj[i].count = (int)c->r[2]; }
    c->r[0] = uid_of(i);
}
static void mlock(CPU *c) { KObj *o = kget(c->r[0], K_MUTEX); c->r[0] = o ? mtx_lock(o, (int)c->r[1], c->r[2], ERR_MUTEX_FAILED_TO_OWN) : ERR_UNKNOWN_UID; }
void hlen_sceKernelLockMutex(CPU *c) { mlock(c); }   /* sceKernelLockMutex */
void hlen_sceKernelTryLockMutex(CPU *c) { KObj *o = kget(c->r[0], K_MUTEX); c->r[0] = o ? mtx_trylock(o, (int)c->r[1], ERR_MUTEX_FAILED_TO_OWN) : ERR_UNKNOWN_UID; } /* sceKernelTryLockMutex */
void hlen_sceKernelUnlockMutex(CPU *c) { KObj *o = kget(c->r[0], K_MUTEX); c->r[0] = o ? mtx_unlock(o, (int)c->r[1]) : ERR_UNKNOWN_UID; } /* sceKernelUnlockMutex */
void hlen_sceKernelDeleteMutex(CPU *c) { KObj *o = kget(c->r[0], K_MUTEX); if (o) kfree(o); c->r[0] = o ? 0 : ERR_UNKNOWN_UID; } /* sceKernelDeleteMutex */

/* LwCond */
void hlen_sceKernelCreateLwCond(CPU *c) {  /* sceKernelCreateLwCond(work, name, attr, lwmutex, opt) */
    int i = kalloc(K_LWCOND, GSTR(c->r[1]));
    kobj[i].lwmutex_work = c->r[3];
    ST32(c->r[0], LW_MAGIC); ST32(c->r[0] + 4, (uint32_t)i);
    c->r[0] = 0;
}
void hlen_sceKernelDeleteLwCond(CPU *c) { KObj *o = lw_get(c->r[0], K_LWCOND); if (o) kfree(o); ST32(c->r[0], 0); c->r[0] = 0; } /* sceKernelDeleteLwCond */
void hlen_sceKernelWaitLwCond(CPU *c) {  /* sceKernelWaitLwCond(work, timeout) — melepas lwmutex terkait selama menunggu */
    KObj *o = lw_get(c->r[0], K_LWCOND); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    KObj *mx = lw_get(o->lwmutex_work, K_LWMUTEX); if (!mx) { c->r[0] = ERR_UNKNOWN_UID; return; }
    uint32_t ptmo = c->r[1];
    struct timespec dl; int hd = 0, to = 0;
    /* Daftar sebagai penunggu SEBELUM lwmutex dilepas. Kalau urutannya terbalik, thread lain bisa mengambil mutex
       lalu memberi sinyal saat penunggu belum terdaftar: sinyal hilang dan pekerjaan tidak pernah dikerjakan. */
    pthread_mutex_lock(&o->m);
    const uint64_t gen = o->signal_gen; o->waiters++;
    pthread_mutex_lock(&mx->m);
    int saved = mx->count;
    mx->owned = 0; mx->count = 0; pthread_cond_broadcast(&mx->cv);
    pthread_mutex_unlock(&mx->m);
    /* satu sinyal hanya boleh diambil penunggu yang sudah ada saat sinyal diberikan */
    while (!(o->lw_pending > 0 && o->signal_gen != gen) && !to) to = timed_wait(o, ptmo, &dl, &hd);
    if (o->lw_pending > 0 && o->signal_gen != gen) { o->lw_pending--; to = 0; }
    o->waiters--;
    if (o->lw_pending > o->waiters) o->lw_pending = o->waiters;
    write_remaining(ptmo, &dl, hd);
    pthread_mutex_unlock(&o->m);
    mtx_lock(mx, saved ? saved : 1, 0, 0);
    c->r[0] = to ? ERR_WAIT_TIMEOUT : 0;
}
void hlen_sceKernelSignalLwCond(CPU *c) {  /* sceKernelSignalLwCond */
    KObj *o = lw_get(c->r[0], K_LWCOND); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m); if (o->waiters > o->lw_pending) { o->lw_pending++; o->signal_gen++; pthread_cond_broadcast(&o->cv); } pthread_mutex_unlock(&o->m);
    c->r[0] = 0;
}
void hlen_sceKernelSignalLwCondAll(CPU *c) {  /* sceKernelSignalLwCondAll */
    KObj *o = lw_get(c->r[0], K_LWCOND); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m); o->lw_pending = o->waiters; o->signal_gen++; pthread_cond_broadcast(&o->cv); pthread_mutex_unlock(&o->m);
    c->r[0] = 0;
}

/* Event flag. attr: SCE_EVENT_WAITMULTIPLE dll. tidak memengaruhi semantik di host. */
void hlen_sceKernelCreateEventFlag(CPU *c) {  /* sceKernelCreateEventFlag(name, attr, bits, opt) */
    int i = kalloc(K_EVF, GSTR(c->r[0])); kobj[i].bits = c->r[2]; c->r[0] = uid_of(i);
}
static int evf_match(uint32_t cur, uint32_t pat, uint32_t mode) { return (mode & 1) ? (cur & pat) != 0 : (cur & pat) == pat; }
static void evf_wait(CPU *c) {  /* (evid, bits, wait, outBits*, timeout* [stack]) */
    KObj *o = kget(c->r[0], K_EVF); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    uint32_t pat = c->r[1], mode = c->r[2], pout = c->r[3], ptmo = STACK_ARG(c, 0);
    if (!pat) { c->r[0] = ERR_EVF_COND; return; }
    struct timespec dl; int hd = 0, to = 0;
    pthread_mutex_lock(&o->m);
    int gen = o->cancel_gen;
    while (!evf_match(o->bits, pat, mode) && !to && gen == o->cancel_gen) to = timed_wait(o, ptmo, &dl, &hd);
    uint32_t r = 0;
    if (pout) ST32(pout, o->bits);
    if (gen != o->cancel_gen) r = ERR_WAIT_CANCEL;
    else if (to) r = ERR_WAIT_TIMEOUT;
    else { if (mode & 2) o->bits = 0; else if (mode & 4) o->bits &= ~pat; }
    write_remaining(ptmo, &dl, hd);
    pthread_mutex_unlock(&o->m);
    c->r[0] = r;
}
void hlen_sceKernelWaitEventFlag(CPU *c) { evf_wait(c); }  /* sceKernelWaitEventFlag */
void hlen_sceKernelWaitEventFlagCB(CPU *c) { evf_wait(c); }  /* sceKernelWaitEventFlagCB */
void hlen_sceKernelSetEventFlag(CPU *c) {                 /* sceKernelSetEventFlag(evid, bits) */
    KObj *o = kget(c->r[0], K_EVF); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m); o->bits |= c->r[1]; pthread_cond_broadcast(&o->cv); pthread_mutex_unlock(&o->m); c->r[0] = 0;
}
void hlen_sceKernelClearEventFlag(CPU *c) {                 /* sceKernelClearEventFlag(evid, bits): bits = pola yang DIPERTAHANKAN (AND) */
    KObj *o = kget(c->r[0], K_EVF); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m); o->bits &= c->r[1]; pthread_mutex_unlock(&o->m); c->r[0] = 0;
}
void hlen_sceKernelDeleteEventFlag(CPU *c) { KObj *o = kget(c->r[0], K_EVF); if (o) kfree(o); c->r[0] = o ? 0 : ERR_UNKNOWN_UID; } /* sceKernelDeleteEventFlag */
void hlen_sceKernelCancelEventFlag(CPU *c) {                 /* sceKernelCancelEventFlag(evid, setPattern, numWaitThreads*) */
    KObj *o = kget(c->r[0], K_EVF); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m); o->bits = c->r[1]; o->cancel_gen++; pthread_cond_broadcast(&o->cv); pthread_mutex_unlock(&o->m);
    if (c->r[2]) ST32(c->r[2], 0);
    c->r[0] = 0;
}

/* ------------------------------------------------------------- semaphore, condition, message pipe */
#define ERR_WAIT_DELETE        0x80028006u
#define ERR_SEMA_OVF           0x80028103u
#define ERR_MSG_PIPE_FULL      0x80028222u
#define ERR_MSG_PIPE_EMPTY     0x80028223u
#define ERR_MSG_PIPE_DELETED   0x80028224u
/* hapus objek yang mungkin sedang ditunggu: bangunkan semua penunggu dan tunggu sampai mereka keluar */
static void kdelete_waited(KObj *o) {
    pthread_mutex_lock(&o->m);
    o->deleted = 1; pthread_cond_broadcast(&o->cv);
    while (o->waiters) { pthread_mutex_unlock(&o->m); usleep(200); pthread_mutex_lock(&o->m); }
    pthread_mutex_unlock(&o->m);
    free(o->pipe); o->pipe = NULL;
    kfree(o);
}
static void delete_waited(CPU *c, int type) {
    KObj *o = kget(c->r[0], type); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    kdelete_waited(o); c->r[0] = 0;
}

void hlen_sceKernelCreateSema(CPU *c) {   /* (name, attr, initVal, maxVal, opt) */
    int i = kalloc(K_SEMA, c->r[0] ? GSTR(c->r[0]) : NULL);
    kobj[i].count = (int)c->r[2]; kobj[i].sem_max = (int)c->r[3];
    c->r[0] = uid_of(i);
}
void hlen_sceKernelWaitSema(CPU *c) {     /* (semaid, need, timeout*) */
    KObj *o = kget(c->r[0], K_SEMA); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    const int need = (int)c->r[1]; const uint32_t ptmo = c->r[2];
    struct timespec dl; int hd = 0, to = 0; uint32_t r = 0;
    pthread_mutex_lock(&o->m);
    o->waiters++;
    while (!o->deleted && o->count < need && !to) to = timed_wait(o, ptmo, &dl, &hd);
    if (o->deleted) r = ERR_WAIT_DELETE;
    else if (o->count >= need) o->count -= need;
    else r = ERR_WAIT_TIMEOUT;
    write_remaining(ptmo, &dl, hd);
    o->waiters--;
    pthread_mutex_unlock(&o->m);
    c->r[0] = r;
}
void hlen_sceKernelSignalSema(CPU *c) {   /* (semaid, n) */
    KObj *o = kget(c->r[0], K_SEMA); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    const int n = (int)c->r[1]; uint32_t r = 0;
    pthread_mutex_lock(&o->m);
    if (n > o->sem_max - o->count) r = ERR_SEMA_OVF;
    else { o->count += n; pthread_cond_broadcast(&o->cv); }
    pthread_mutex_unlock(&o->m);
    c->r[0] = r;
}
void hlen_sceKernelDeleteSema(CPU *c) { delete_waited(c, K_SEMA); }

void hlen_sceKernelCreateCond(CPU *c) {   /* (name, attr, mutexId, opt) */
    if (!kget(c->r[2], K_MUTEX)) { c->r[0] = ERR_UNKNOWN_UID; return; }
    int i = kalloc(K_COND, c->r[0] ? GSTR(c->r[0]) : NULL);
    kobj[i].cond_mutex = c->r[2];
    c->r[0] = uid_of(i);
}
void hlen_sceKernelWaitCond(CPU *c) {     /* (condid, timeout*): mutex terkait dilepas selama menunggu */
    KObj *o = kget(c->r[0], K_COND); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    KObj *mx = kget(o->cond_mutex, K_MUTEX); if (!mx) { c->r[0] = ERR_UNKNOWN_UID; return; }
    const uint32_t ptmo = c->r[1];
    struct timespec dl; int hd = 0, to = 0; uint32_t r = 0;
    pthread_mutex_lock(&o->m);            /* dikunci sebelum mutex dilepas agar sinyal tidak terlewat */
    o->waiters++;
    const uint64_t gen = o->signal_gen;
    pthread_mutex_lock(&mx->m);
    const int saved = mx->count;
    mx->owned = 0; mx->count = 0; pthread_cond_broadcast(&mx->cv);
    pthread_mutex_unlock(&mx->m);
    while (!o->deleted && o->signal_gen == gen && !to) to = timed_wait(o, ptmo, &dl, &hd);
    if (o->deleted) r = ERR_WAIT_DELETE;
    else if (o->signal_gen == gen) r = ERR_WAIT_TIMEOUT;
    write_remaining(ptmo, &dl, hd);
    o->waiters--;
    pthread_mutex_unlock(&o->m);
    mtx_lock(mx, saved ? saved : 1, 0, 0);
    c->r[0] = r;
}
void hlen_sceKernelSignalCond(CPU *c) {
    KObj *o = kget(c->r[0], K_COND); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m);
    if (o->waiters) { o->signal_gen++; pthread_cond_broadcast(&o->cv); }   /* bangun palsu diperbolehkan */
    pthread_mutex_unlock(&o->m);
    c->r[0] = 0;
}
void hlen_sceKernelDeleteCond(CPU *c) { delete_waited(c, K_COND); }

/* message pipe: cincin byte. waitMode: bit0 FULL (seluruh ukuran; tanpa bit = sebanyak yang bisa, minimal 1),
   0x10 jangan menunggu, 0x100 baca tanpa mengambil (nilai dari Vita3K). Pipe berukuran 0 diberi penyangga 4 KiB
   (di Vita pengirim dan penerima bertemu langsung; perbedaan ini belum diuji). */
void hlen_sceKernelCreateMsgPipe(CPU *c) {   /* (name, type, attr, bufSize, opt) */
    const uint32_t cap = c->r[3] ? c->r[3] : 0x1000;
    uint8_t *buf = malloc(cap);
    if (!buf) { c->r[0] = 0x8002710Bu; return; }
    int i = kalloc(K_MSGPIPE, c->r[0] ? GSTR(c->r[0]) : NULL);
    kobj[i].pipe = buf; kobj[i].pipe_cap = cap;
    c->r[0] = uid_of(i);
}
static void pipe_transfer(CPU *c, int sending) {   /* (uid, msg, size, waitMode, [pResult, timeout*]) */
    KObj *o = kget(c->r[0], K_MSGPIPE); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    const uint32_t msg = c->r[1], size = c->r[2], mode = c->r[3], presult = STACK_ARG(c, 0), ptmo = STACK_ARG(c, 1);
    const int full = (mode & 1) != 0, no_wait = (mode & 0x10) != 0, keep = !sending && (mode & 0x100) != 0;
    uint32_t total = 0, r = 0;
    struct timespec dl; int hd = 0, to = 0;
    pthread_mutex_lock(&o->m);
    o->waiters++;
    while (total < size) {
        if (o->deleted) { r = ERR_MSG_PIPE_DELETED; break; }
        const uint32_t have = sending ? o->pipe_cap - o->pipe_used : o->pipe_used;
        uint32_t need = 1;
        if (full) need = size - total < o->pipe_cap ? size - total : o->pipe_cap;
        if (have >= need) {
            const uint32_t n = have < size - total ? have : size - total;
            const uint32_t start = sending ? (o->pipe_head + o->pipe_used) % o->pipe_cap : o->pipe_head;
            for (uint32_t k = 0; k < n; k++) {
                if (sending) o->pipe[(start + k) % o->pipe_cap] = MEM[msg + total + k];
                else MEM[msg + total + k] = o->pipe[(start + k) % o->pipe_cap];
            }
            if (sending) o->pipe_used += n;
            else if (!keep) { o->pipe_head = (o->pipe_head + n) % o->pipe_cap; o->pipe_used -= n; }
            total += n;
            pthread_cond_broadcast(&o->cv);
            if (!full || keep) break;
            continue;
        }
        if (no_wait) { r = sending ? ERR_MSG_PIPE_FULL : ERR_MSG_PIPE_EMPTY; break; }
        if (to) { r = ERR_WAIT_TIMEOUT; break; }
        to = timed_wait(o, ptmo, &dl, &hd);
    }
    if (presult) ST32(presult, total);
    write_remaining(ptmo, &dl, hd);
    o->waiters--;
    pthread_mutex_unlock(&o->m);
    c->r[0] = r;
}
void hlen_sceKernelSendMsgPipe(CPU *c) { pipe_transfer(c, 1); }
void hlen_sceKernelReceiveMsgPipe(CPU *c) { pipe_transfer(c, 0); }
void hlen_sceKernelDeleteMsgPipe(CPU *c) { delete_waited(c, K_MSGPIPE); }

void hlen_sceKernelTryLockLwMutex(CPU *c) {   /* (work, count) */
    KObj *o = lw_get(c->r[0], K_LWMUTEX);
    c->r[0] = o ? mtx_trylock(o, (int)c->r[1], ERR_LW_MUTEX_FAILED_TO_OWN) : ERR_UNKNOWN_UID;
}

/* ------------------------------------------------------------- thread */
static __thread CPU *tls_cpu; static __thread int tls_tid;
static pthread_once_t main_once = PTHREAD_ONCE_INIT;
static int main_tid;
static volatile int main_ready;
static void main_init(void) { main_tid = kalloc(K_THREAD, "main"); kobj[main_tid].started = 1; __atomic_store_n(&main_ready, 1, __ATOMIC_RELEASE); }
/* jalur cepat: pthread_once memakai mutex dan jadi macet saat banyak thread memanggilnya */
#define ENSURE_MAIN() do { if (__builtin_expect(!__atomic_load_n(&main_ready, __ATOMIC_ACQUIRE), 0)) pthread_once(&main_once, main_init); } while (0)
void hle_thread_attach_main(CPU *c) { ENSURE_MAIN(); tls_cpu = c; tls_tid = main_tid; kobj[main_tid].cpu = c; }

#ifdef __SWITCH__
void switch_spread_thread(const char *role, int preferred);   /* switch_setup.c */
#endif
static void *thread_tramp(void *arg) {
    KObj *o = arg;
#ifdef __SWITCH__
    switch_spread_thread(o->name, 2);
#endif
    CPU *c = calloc(1, sizeof(CPU));
    o->cpu = c; tls_cpu = c; tls_tid = (int)(o - kobj);
    uint32_t sp = (o->stack_base + o->stack_size) & ~7u;
    uint32_t argp = 0;
    if (o->arglen && o->argcopy) {         /* blok argumen (disalin saat StartThread) ke puncak stack thread baru */
        sp = (sp - o->arglen) & ~7u;
        memcpy(MEM + sp, o->argcopy, o->arglen);
        free(o->argcopy); o->argcopy = NULL;
        argp = sp;
    }
    c->r[13] = sp; c->r[0] = o->arglen; c->r[1] = argp; c->r[14] = 0;
    call_indirect(c, o->entry);
    pthread_mutex_lock(&o->m); o->exit_status = c->r[0]; o->finished = 1; pthread_cond_broadcast(&o->cv); pthread_mutex_unlock(&o->m);
    return NULL;
}
static uint32_t stack_next = GUEST_STACK_BASE;
static pthread_mutex_t stack_lock = PTHREAD_MUTEX_INITIALIZER;
void hlen_sceKernelCreateThread(CPU *c) {  /* sceKernelCreateThread(name, entry, prio, stackSize, [attr, affinity, opt]) */
    int i = kalloc(K_THREAD, GSTR(c->r[0]));
    KObj *o = &kobj[i];
    o->entry = c->r[1];
    o->prio = (int32_t)c->r[2]; o->attr = STACK_ARG(c, 0); o->affinity = (int32_t)STACK_ARG(c, 1);
    o->stack_size = (c->r[3] + 0xFFF) & ~0xFFFu;
    if (o->stack_size < 0x4000) o->stack_size = 0x4000;
    pthread_mutex_lock(&stack_lock);
    o->stack_base = stack_next; stack_next += o->stack_size + 0x1000;
    pthread_mutex_unlock(&stack_lock);
    if (stack_next > GUEST_STACK_END) { fprintf(stderr, "kernel: ruang stack guest habis\n"); abort(); }
    c->r[0] = uid_of(i);
}
void hlen_sceKernelStartThread(CPU *c) {  /* sceKernelStartThread(thid, arglen, argp) */
    KObj *o = kget(c->r[0], K_THREAD); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    o->arglen = c->r[1]; o->argp = c->r[2]; o->started = 1;
    o->argcopy = NULL;
    if (o->arglen && o->argp) { o->argcopy = malloc(o->arglen); memcpy(o->argcopy, MEM + o->argp, o->arglen); }
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8u << 20);
    pthread_create(&o->th, &a, thread_tramp, o);
    c->r[0] = 0;
}
static void wait_end(CPU *c) {  /* (thid, stat*, timeout*) */
    KObj *o = kget(c->r[0], K_THREAD); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    struct timespec dl; int hd = 0, to = 0;
    pthread_mutex_lock(&o->m);
    while (!o->finished && !to) to = timed_wait(o, c->r[2], &dl, &hd);
    if (!to && c->r[1]) ST32(c->r[1], o->exit_status);
    pthread_mutex_unlock(&o->m);
    c->r[0] = to ? ERR_WAIT_TIMEOUT : 0;
}
void hlen_sceKernelWaitThreadEnd(CPU *c) { wait_end(c); }   /* sceKernelWaitThreadEnd */
void hlen_sceKernelDeleteThread(CPU *c) {                  /* sceKernelDeleteThread */
    KObj *o = kget(c->r[0], K_THREAD); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    if (o->started) pthread_join(o->th, NULL);
    free(o->cpu); kfree(o); c->r[0] = 0;
}
void hlen_sceKernelExitDeleteThread(CPU *c) {                  /* sceKernelExitDeleteThread(status) */
    KObj *o = &kobj[tls_tid];
    pthread_mutex_lock(&o->m); o->exit_status = c->r[0]; o->finished = 1; pthread_cond_broadcast(&o->cv); pthread_mutex_unlock(&o->m);
    pthread_exit(NULL);
}
void hlen_sceKernelGetThreadId(CPU *c) { c->r[0] = uid_of(tls_tid ? tls_tid : main_tid); }   /* sceKernelGetThreadId */
/* Game menunggu vblank dan antrean dengan memanggil jeda 1 us berulang-ulang (f_8145250C). Di Switch jeda sependek itu
   sama saja dengan berputar: satu inti terpakai tanpa pekerjaan. Jeda paling pendek dibulatkan ke atas. */
#define DELAY_MIN_US 100u
/* pengukuran (senran_perf.h): total waktu dan jumlah jeda DelayThread semua thread game */
uint64_t hle_delay_ns, hle_delay_calls;
/* per pemanggil (thread + alamat kembali): siapa yang paling banyak menunggu lewat DelayThread */
#define DELAY_TAB 48
static struct { int tid; uint32_t lr, ch[3]; uint64_t ns, n; } delay_tab[DELAY_TAB];
static pthread_mutex_t delay_mtx = PTHREAD_MUTEX_INITIALIZER;
static void delay_note(int tid, uint32_t lr, uint32_t sp, uint64_t ns) {
    /* rantai pemanggil perkiraan: tiga nilai di tumpukan yang tampak seperti alamat kembali Thumb di kode eboot */
    uint32_t ch[3] = { 0, 0, 0 };
    int nc = 0;
    for (int w = 0; w < 48 && nc < 3; w++) {
        uint32_t v = LD32(sp + 4u * (uint32_t)w);
        if ((v & 1) && v >= 0x81000000u && v < 0x81800000u) ch[nc++] = v;
    }
    pthread_mutex_lock(&delay_mtx);
    int i = 0;
    while (i < DELAY_TAB && delay_tab[i].n && !(delay_tab[i].tid == tid && delay_tab[i].lr == lr && delay_tab[i].ch[0] == ch[0] && delay_tab[i].ch[1] == ch[1])) i++;
    if (i < DELAY_TAB) { delay_tab[i].tid = tid; delay_tab[i].lr = lr; memcpy(delay_tab[i].ch, ch, sizeof ch); delay_tab[i].ns += ns; delay_tab[i].n++; }
    pthread_mutex_unlock(&delay_mtx);
}
/* tulis lima pemanggil terbesar ke stderr lalu kosongkan; frames = jumlah frame pada jendela */
void hle_delay_report(double frames) {
    pthread_mutex_lock(&delay_mtx);
    for (int k = 0; k < 10; k++) {
        int b = -1;
        for (int i = 0; i < DELAY_TAB; i++) if (delay_tab[i].n && (b < 0 || delay_tab[i].ns > delay_tab[b].ns)) b = i;
        if (b < 0) break;
        fprintf(stderr, "[game]   thread '%s' dari 0x%08X <- 0x%08X <- 0x%08X <- 0x%08X: %.1f ms/frame (%.1f kali/frame)\n", kobj[delay_tab[b].tid].name, delay_tab[b].lr,
                delay_tab[b].ch[0], delay_tab[b].ch[1], delay_tab[b].ch[2], delay_tab[b].ns / 1e6 / frames, delay_tab[b].n / frames);
        delay_tab[b].n = 0; delay_tab[b].ns = 0;
    }
    memset(delay_tab, 0, sizeof delay_tab);
    pthread_mutex_unlock(&delay_mtx);
}
static void delay_thread(CPU *c) {
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    usleep(c->r[0] < DELAY_MIN_US ? DELAY_MIN_US : c->r[0]);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    __atomic_fetch_add(&hle_delay_ns, (uint64_t)((t1.tv_sec - t0.tv_sec) * 1000000000LL + (t1.tv_nsec - t0.tv_nsec)), __ATOMIC_RELAXED);
    __atomic_fetch_add(&hle_delay_calls, 1, __ATOMIC_RELAXED);
    delay_note(tls_tid, c->r[14], c->r[13], (uint64_t)((t1.tv_sec - t0.tv_sec) * 1000000000LL + (t1.tv_nsec - t0.tv_nsec)));
    c->r[0] = 0;
}
void hlen_sceKernelDelayThread(CPU *c) { delay_thread(c); }      /* sceKernelDelayThread(us) */
void hlen_sceKernelDelayThreadCB(CPU *c) { delay_thread(c); }    /* sceKernelDelayThreadCB(us) */
void hlen_sceKernelChangeThreadPriority(CPU *c) { (void)c; c->r[0] = 0; }   /* sceKernelChangeThreadPriority: prioritas tidak diemulasi di host */
void hlen_sceKernelChangeThreadCpuAffinityMask(CPU *c) { (void)c; c->r[0] = 0; }   /* sceKernelChangeThreadCpuAffinityMask: diabaikan di host */
void hlen_sceKernelGetThreadCurrentPriority(CPU *c) { c->r[0] = 160; }          /* sceKernelGetThreadCurrentPriority: belum diemulasi (nilai default SCE 160 = 0xA0) */
void hlen_sceKernelGetThreadExitStatus(CPU *c) {                          /* sceKernelGetThreadExitStatus(thid, status*) */
    KObj *o = kget(c->r[0], K_THREAD); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    if (!o->finished) { c->r[0] = 0x80028028u; return; }  /* SCE_KERNEL_ERROR_NOT_DORMANT */
    if (c->r[1]) ST32(c->r[1], o->exit_status);
    c->r[0] = 0;
}

/* ------------------------------------------------------------- memori blok */
/* sceKernelAllocMemBlock(name, type, size, opt). Aturan alignment & error mengikuti Vita3K ksceKernelAllocMemBlock:
   alignment = max(min tipe (CDRAM 256KiB, PHYCONT 1MiB, lain 4KiB), opt->alignment, size & -size).
   Terverifikasi perlu: pool GPU game (fn_81225486) pas tepat 0x424000 hanya jika base blok 'CpuMemAlloc' (0x700000) selaras 1MiB. */
void hlen_sceKernelAllocMemBlock(CPU *c) {
    uint32_t type = c->r[1], sz = c->r[2], opt = c->r[3];
    if (!c->r[0] || !sz) { c->r[0] = 0x80020005u; return; }                 /* INVALID_ARGUMENT */
    uint32_t part = type & 0x00F00000u, align;
    if (type & 0xF0000000u) align = 0x1000;
    else if (part == 0x00400000u) align = 0x40000;                         /* CDRAM */
    else if (part == 0x00800000u) align = 0x100000;                        /* PHYCONT */
    else align = 0x1000;
    if (sz % align) { c->r[0] = part == 0x00400000u ? 0x80024309u : part == 0x00800000u ? 0x80020005u : 0x80024B05u; return; }
    if (opt && (LD32(opt + 4) & 4u)) {                                      /* ATTR_HAS_ALIGNMENT */
        uint32_t oa = LD32(opt + 8);
        if (oa & (oa - 1)) { c->r[0] = 0x80020005u; return; }
        if (oa > align) align = oa;
    }
    if ((sz & (0u - sz)) > align) align = sz & (0u - sz);
    int i = kalloc(K_MEMBLOCK, GSTR(c->r[0]));
    uint32_t b = gheap_memalign(&g_heap, align, sz);
    if (!b) { kfree(&kobj[i]); c->r[0] = 0x8002710Bu; return; }            /* NO_MEMORY */
    memset(MEM + b, 0, sz);
    kobj[i].base = b; kobj[i].size = sz;
    c->r[0] = uid_of(i);
    if (trace_kernel()) fprintf(stderr, "[kernel] AllocMemBlock '%s' type=0x%08X size=0x%X align=0x%X -> uid 0x%08X base 0x%08X\n", kobj[i].name, type, sz, align, c->r[0], b);
}
void hlen_sceKernelFreeMemBlock(CPU *c) {  /* sceKernelFreeMemBlock(uid) */
    KObj *o = kget(c->r[0], K_MEMBLOCK); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    gheap_free(&g_heap, o->base); kfree(o); c->r[0] = 0;
}
void hlen_sceKernelGetMemBlockBase(CPU *c) {  /* sceKernelGetMemBlockBase(uid, void **base) */
    KObj *o = kget(c->r[0], K_MEMBLOCK); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    ST32(c->r[1], o->base); c->r[0] = 0;
    if (trace_kernel()) fprintf(stderr, "[kernel] GetMemBlockBase -> 0x%08X\n", o->base);
}
void hlen_sceKernelGetFreeMemorySize(CPU *c) {  /* sceKernelGetFreeMemorySize(info*): {size, size_user, size_cdram, size_phycont} */
    uint32_t p = c->r[0];
    uint32_t free_ = GUEST_HEAP_SIZE - g_heap.used;
    if (LD32(p) >= 16) { ST32(p + 4, free_); ST32(p + 8, 0x10000000u); ST32(p + 12, 0x01000000u); }
    c->r[0] = 0;
}

/* ------------------------------------------------------------- waktu */
static uint64_t t0;
static uint64_t now_us(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t u = (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
    if (!t0) t0 = u;
    return u - t0;
}
void hlen_sceKernelGetProcessTime(CPU *c) { uint64_t u = now_us(); ST32(c->r[0], (uint32_t)u); ST32(c->r[0] + 4, (uint32_t)(u >> 32)); c->r[0] = 0; } /* sceKernelGetProcessTime(clock*) */
void hlen_sceKernelGetProcessTimeWide(CPU *c) { uint64_t u = now_us(); c->r[0] = (uint32_t)u; c->r[1] = (uint32_t)(u >> 32); } /* sceKernelGetProcessTimeWide */
void hlen_sceKernelGetProcessTimeLow(CPU *c) { c->r[0] = (uint32_t)now_us(); }   /* sceKernelGetProcessTimeLow */
void hlen_sceKernelGetSystemTimeWide(CPU *c) { uint64_t u = now_us(); c->r[0] = (uint32_t)u; c->r[1] = (uint32_t)(u >> 32); }
/* 0x9F793F84 = sceKernelGetMainModuleSdkVersion (basis data NID Vita3K): fw_version di SceProcessParam eboot. */
void hlen_nid_SceLibKernel_9F793F84(CPU *c) { c->r[0] = LD32(RECOMP_EBOOT_PROCESS_PARAM + 0xC); }
void hlen_sceKernelExitThread(CPU *c) {   /* sceKernelExitThread(status) */
    KObj *o = &kobj[tls_tid];
    pthread_mutex_lock(&o->m); o->exit_status = c->r[0]; o->finished = 1; pthread_cond_broadcast(&o->cv); pthread_mutex_unlock(&o->m);
    pthread_exit(NULL);
}
void hlen___stack_chk_fail(CPU *c) { (void)c; fprintf(stderr, "[guest] __stack_chk_fail\n"); abort(); }
void hlen___sce_aeabi_idiv0(CPU *c) { c->r[0] = 0; }   /* pembagian 0 → hasil 0 (perilaku runtime ARM EABI default) */
void hlen___sce_aeabi_ldiv0(CPU *c) { c->r[0] = 0; c->r[1] = 0; }

/* ---- antarmuka untuk lapisan C++ (compat Vita3K) */
uint32_t hle_current_thread_uid(void) { ENSURE_MAIN(); return uid_of(tls_tid ? tls_tid : main_tid); }
CPU *rt_current_cpu(void) { return tls_cpu; }
/* panggil fungsi guest dengan CPU sementara. sp=0 → di bawah SP thread pemanggil (atau stack darurat). */
uint32_t rt_call_guest(uint32_t fn, const uint32_t *args, int nargs, uint32_t sp) {
    CPU tmp; memset(&tmp, 0, sizeof tmp);
    if (!sp) {
        if (tls_cpu) sp = (tls_cpu->r[13] - 0x200u) & ~7u;
        else {
            static uint32_t emerg_next = 0; pthread_mutex_lock(&stack_lock);
            if (!emerg_next) { emerg_next = stack_next; stack_next += 0x41000; } sp = emerg_next + 0x40000; pthread_mutex_unlock(&stack_lock);
        }
    }
    if (nargs > 4) {                     /* argumen ke-5 dst di stack, sp tetap selaras 8 (AAPCS) */
        sp = (sp - 4u * (uint32_t)(nargs - 4)) & ~7u;
        for (int i = 4; i < nargs; i++) ST32(sp + 4u * (uint32_t)(i - 4), args[i]);
    }
    tmp.r[13] = sp;
    for (int i = 0; i < nargs && i < 4; i++) tmp.r[i] = args[i];
    if (tls_cpu) memcpy(tmp.s, tls_cpu->s, sizeof tmp.s), tmp.fpscr = tls_cpu->fpscr;
    tmp.r[14] = 0;
    CPU *saved = tls_cpu; tls_cpu = &tmp;
    call_indirect(&tmp, fn);
    tls_cpu = saved;
    return tmp.r[0];
}
/* stack guest baru untuk thread HLE (mis. antrean display GXM) */
uint32_t hle_alloc_guest_stack(uint32_t size) {
    size = (size + 0xFFF) & ~0xFFFu;
    pthread_mutex_lock(&stack_lock); uint32_t b = stack_next; stack_next += size + 0x1000; pthread_mutex_unlock(&stack_lock);
    return b + size;
}

void hle_set_current_cpu(CPU *c) { tls_cpu = c; }

/* sceKernelGetTLSAddr(key): pointer slot TLS milik thread berjalan (area 0x400 byte per thread di heap guest) */
void hlen_sceKernelGetTLSAddr(CPU *c) {
    ENSURE_MAIN();
    KObj *o = &kobj[tls_tid ? tls_tid : main_tid];
    if (!o->tls_area) { o->tls_area = gheap_memalign(&g_heap, 16, 0x400); memset(MEM + o->tls_area, 0, 0x400); }
    uint32_t key = c->r[0];
    c->r[0] = key < 0x100 ? o->tls_area + 4 * key : 0;
}
/* sceKernelGetThreadInfo(thid, info*) — SceKernelThreadInfo 0x80 byte (vita-headers psp2common/kernel/threadmgr.h).
   Hanya kolom yang diketahui runtime yang diisi; prioritas/affinity = nilai saat CreateThread. */
void hlen_sceKernelGetThreadInfo(CPU *c) {
    ENSURE_MAIN();
    uint32_t id = c->r[0] ? c->r[0] : uid_of(tls_tid ? tls_tid : main_tid);
    KObj *o = kget(id, K_THREAD); uint32_t p = c->r[1];
    if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    uint32_t sz = LD32(p); if (sz > 0x80) sz = 0x80;
    memset(MEM + p + 4, 0, sz - 4);
    strncpy((char *)MEM + p + 8, o->name, 31);
    ST32(p + 0x28, o->attr); ST32(p + 0x2C, o->finished ? 0x10u : 0x1u);
    ST32(p + 0x30, o->entry); ST32(p + 0x34, o->stack_base); ST32(p + 0x38, o->stack_size);
    ST32(p + 0x3C, (uint32_t)o->prio); ST32(p + 0x40, (uint32_t)o->prio);
    ST32(p + 0x44, (uint32_t)o->affinity); ST32(p + 0x48, (uint32_t)o->affinity);
    c->r[0] = 0;
}
/* sinyal thread: semafor biner per thread (psp2/kernel/threadmgr/signal.h) */
void hlen_sceKernelSendSignal(CPU *c) {
    KObj *o = kget(c->r[0], K_THREAD); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    pthread_mutex_lock(&o->m);
    if (o->signal_pending) { pthread_mutex_unlock(&o->m); c->r[0] = 0x80028121u; return; }  /* ALREADY_SENT */
    o->signal_pending = 1; pthread_cond_broadcast(&o->cv); pthread_mutex_unlock(&o->m);
    c->r[0] = 0;
}
void hlen_sceKernelWaitSignal(CPU *c) {   /* (unk0, delay_us, timeout*) */
    ENSURE_MAIN();
    KObj *o = &kobj[tls_tid ? tls_tid : main_tid];
    if (c->r[1]) usleep(c->r[1]);
    struct timespec dl; int hd = 0, to = 0;
    pthread_mutex_lock(&o->m);
    while (!o->signal_pending && !to) to = timed_wait(o, c->r[2], &dl, &hd);
    if (!to) o->signal_pending = 0;
    write_remaining(c->r[2], &dl, hd);
    pthread_mutex_unlock(&o->m);
    c->r[0] = to ? ERR_WAIT_TIMEOUT : 0;
}
void hlen_sceClibMemcpy_safe(CPU *c) { memmove(MEM + c->r[0], MEM + c->r[1], c->r[2]); }
void hlen_sceClibStrncpy(CPU *c) { strncpy((char *)MEM + c->r[0], (const char *)MEM + c->r[1], c->r[2]); }
void hlen_sceClibAbort(CPU *c) { (void)c; fprintf(stderr, "[guest] sceClibAbort\n"); abort(); }
/* ScePerf (Razor profiler) & SceUlobj (dukungan debugger objek user-level): tidak ada profiler/debugger → sukses tanpa efek */
void hlen__sceRazorCpuWriteFiberUltPkt(CPU *c) { c->r[0] = 0; }
void hlen__sceCpuRazorPopFiberUserMarker(CPU *c) { c->r[0] = 0; }
void hlen__sceCpuRazorPushFiberUserMarker(CPU *c) { c->r[0] = 0; }
void hlen__sceUlobjMgrRegisterLibultProtocolRevision(CPU *c) { c->r[0] = 0; }
void hlen__sceUlobjMgrStartSupportingUserlevelObject(CPU *c) { c->r[0] = 0; }
void hlen__sceUlobjMgrStopSupportingUserlevelObject(CPU *c) { c->r[0] = 0; }
/* TPIDRURO: thread pointer read-only per thread. Isi yang ditulis kernel Vita di sana belum terverifikasi →
   blok guest 0x800 byte bernilai nol per thread (dipakai libc LLE untuk data per-thread). */
uint32_t rt_tpidruro(CPU *c) {
    (void)c; ENSURE_MAIN();
    KObj *o = &kobj[tls_tid ? tls_tid : main_tid];
    if (!o->tp_area) { o->tp_area = gheap_memalign(&g_heap, 16, 0x800); memset(MEM + o->tp_area, 0, 0x800); }
    return o->tp_area;
}

/* tambahan Toukiden */
void hlen_sceKernelPollEventFlag(CPU *c) {  /* (evid, bits, waitMode, outBits*) */
    KObj *o = kget(c->r[0], K_EVF); if (!o) { c->r[0] = ERR_UNKNOWN_UID; return; }
    uint32_t pat = c->r[1], mode = c->r[2], pout = c->r[3];
    if (!pat) { c->r[0] = ERR_EVF_COND; return; }
    pthread_mutex_lock(&o->m);
    if (pout) ST32(pout, o->bits);
    uint32_t r = 0x80028202u; /* SCE_KERNEL_ERROR_EVENT_COND */
    if (evf_match(o->bits, pat, mode)) { r = 0; if (mode & 2) o->bits = 0; else if (mode & 4) o->bits &= ~pat; }
    pthread_mutex_unlock(&o->m);
    c->r[0] = r;
}
void hlen_sceKernelWaitThreadEndCB(CPU *c) { wait_end(c); }
/* handler event thread tidak dipanggil */
void hlen_sceKernelRegisterThreadEventHandler(CPU *c) { c->r[0] = 0x40F00001u; }
void hlen_sceKernelUnregisterThreadEventHandler(CPU *c) { c->r[0] = 0; }
