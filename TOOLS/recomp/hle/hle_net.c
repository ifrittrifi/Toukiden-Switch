/* hle_net.c — SceNet/NetCtl/Ssl/Http/Voice/NearUtil/AdhocMatching + dialog NetCheck: stub offline.
   Tanda tangan: vita-headers. Init/term sukses; operasi jaringan mengembalikan error; parameter keluaran hanya diisi bila fungsi sukses. */
#include "recomp_funcs.h"
#include "hle_util.h"
#include "guest_heap.h"
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NET_ERR_DOWN       0x80410132u  /* SCE_NET_ERROR_ENETDOWN; dipakai port ini untuk semua operasi jaringan (kode per library belum diverifikasi) */
#define DLG_ERR_BUSY       0x80020401u
#define DLG_ERR_NOT_DONE   0x80020410u
#define DLG_ERR_NOT_IN_USE 0x80020411u
#define RET(v) do { c->r[0] = (uint32_t)(v); return; } while (0)
/* log_net=1 (SENRAN_TRACE_NET): catat panggilan jaringan; panggilan yang sama berturut-turut hanya sekali, maksimal 2000 baris */
static void net_trace(const char *name, const char *result) {
    static int trace = -1, lines = 0;
    static const char *last = "";
    if (trace < 0) trace = getenv("SENRAN_TRACE_NET") != NULL;
    if (!trace || lines >= 2000 || !strcmp(last, name)) return;
    last = name; lines++;
    fprintf(stderr, "[net] %s -> %s\n", name, result);
}
#define OK(n)  void hlen_##n(CPU *c) { net_trace(#n, "sukses"); c->r[0] = 0; }
static void net_offline(CPU *c, const char *name) {
    net_trace(name, "offline");
    c->r[0] = NET_ERR_DOWN;
}
#define OFF(n) void hlen_##n(CPU *c) { net_offline(c, #n); }

/* SceNet */
OK(sceNetInit) OK(sceNetTerm)
void hlen_sceNetHtons(CPU *c) { uint16_t v = (uint16_t)c->r[0]; RET((uint16_t)((v << 8) | (v >> 8))); }
OFF(sceNetGetSockInfo)

/* Socket tiruan: bisa dibuka dan diatur, kiriman dianggap terkirim, tidak pernah ada data masuk. Dipakai lobi
   adhoc (librudp, adhoc_matching) tanpa pemain lain. Tidak ada lalu lintas jaringan sungguhan. */
#define NET_E(e)   (0x80410100u | (e))
#define E_INTR     4u
#define E_BADF     9u
#define E_AGAIN    35u
#define E_NETDOWN  50u
#define E_NOTCONN  57u
#define MAX_SOCK   64
#define MAX_EPOLL  8
#define MAX_WATCH  64
typedef struct {
    int used, nonblock, sticky_abort, shut_rd, bound, connected;
    uint32_t serial, aborts, rcvtimeo_us;
    uint8_t local[16], peer[16];
} Sock;
typedef struct { int used; struct { int used, sock; uint32_t events; uint8_t data[8]; } watch[MAX_WATCH]; } Epoll;
static Sock socks[MAX_SOCK];
static Epoll epolls[MAX_EPOLL];
static pthread_mutex_t net_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t net_cv = PTHREAD_COND_INITIALIZER;

static uint32_t net_errno_addr(void) {      /* errno per thread di memori guest */
    static __thread uint32_t a;
    if (!a) { a = gheap_malloc(&g_heap, 4); ST32(a, 0); }
    return a;
}
static void net_error(CPU *c, uint32_t e) { ST32(net_errno_addr(), e); c->r[0] = NET_E(e); }
void hlen_sceNetErrnoLoc(CPU *c) { c->r[0] = net_errno_addr(); }
static Sock *sock_get(uint32_t id) { return id > 0 && id < MAX_SOCK && socks[id].used ? &socks[id] : NULL; }
static void deadline_in(struct timespec *dl, uint32_t us) {
    clock_gettime(CLOCK_REALTIME, dl);
    dl->tv_sec += us / 1000000; dl->tv_nsec += (long)(us % 1000000) * 1000;
    if (dl->tv_nsec >= 1000000000L) { dl->tv_sec++; dl->tv_nsec -= 1000000000L; }
}

void hlen_sceNetSocket(CPU *c) {
    net_trace("sceNetSocket", "tiruan");
    pthread_mutex_lock(&net_lock);
    for (uint32_t id = 1; id < MAX_SOCK; id++) if (!socks[id].used) {
        const uint32_t serial = socks[id].serial + 1;
        memset(&socks[id], 0, sizeof socks[id]);
        socks[id].used = 1; socks[id].serial = serial;
        pthread_mutex_unlock(&net_lock);
        c->r[0] = id; return;
    }
    pthread_mutex_unlock(&net_lock);
    net_error(c, E_NETDOWN);
}
static void sock_address(CPU *c, int peer) {   /* bind / connect: (s, addr, addrlen) */
    pthread_mutex_lock(&net_lock);
    Sock *s = sock_get(c->r[0]);
    if (!s || !c->r[1]) { pthread_mutex_unlock(&net_lock); net_error(c, E_BADF); return; }
    uint8_t *to = peer ? s->peer : s->local;
    memcpy(to, MEM + c->r[1], 16);
    if (peer) s->connected = 1;
    else {
        s->bound = 1;
        if (!to[2] && !to[3]) { const uint32_t port = 49152 + c->r[0]; to[2] = port >> 8; to[3] = port & 0xFF; }
    }
    pthread_mutex_unlock(&net_lock);
    c->r[0] = 0;
}
void hlen_sceNetBind(CPU *c) { net_trace("sceNetBind", "tiruan"); sock_address(c, 0); }
void hlen_sceNetConnect(CPU *c) { net_trace("sceNetConnect", "tiruan"); sock_address(c, 1); }
static void sock_name(CPU *c, int peer) {      /* (s, name, namelen*) */
    pthread_mutex_lock(&net_lock);
    Sock *s = sock_get(c->r[0]);
    if (!s || !c->r[1]) { pthread_mutex_unlock(&net_lock); net_error(c, E_BADF); return; }
    if (peer && !s->connected) { pthread_mutex_unlock(&net_lock); net_error(c, E_NOTCONN); return; }
    uint8_t name[16];
    memcpy(name, peer ? s->peer : s->local, 16);
    pthread_mutex_unlock(&net_lock);
    if (!peer) { name[0] = 16; name[1] = 2; name[4] = 127; name[5] = 0; name[6] = 0; name[7] = 1; }
    memcpy(MEM + c->r[1], name, 16);
    if (c->r[2]) ST32(c->r[2], 16);
    c->r[0] = 0;
}
void hlen_sceNetGetsockname(CPU *c) { sock_name(c, 0); }
void hlen_sceNetGetpeername(CPU *c) { sock_name(c, 1); }
void hlen_sceNetSetsockopt(CPU *c) {           /* (s, level, optname, optval, optlen) */
    pthread_mutex_lock(&net_lock);
    Sock *s = sock_get(c->r[0]);
    if (!s) { pthread_mutex_unlock(&net_lock); net_error(c, E_BADF); return; }
    if (c->r[1] == 0xFFFFu && c->r[3] && STACK_ARG(c, 0) >= 4) {
        if (c->r[2] == 0x1100u) s->nonblock = LD32(c->r[3]) != 0;          /* SO_NBIO */
        else if (c->r[2] == 0x1006u) s->rcvtimeo_us = LD32(c->r[3]);       /* SO_RCVTIMEO */
    }
    pthread_mutex_unlock(&net_lock);
    c->r[0] = 0;
}
void hlen_sceNetGetsockopt(CPU *c) {           /* (s, level, optname, optval, optlen*) : semua nilai 0 (tanpa error) */
    const uint32_t plen = STACK_ARG(c, 0);
    if (!sock_get(c->r[0])) { net_error(c, E_BADF); return; }
    if (c->r[3]) ST32(c->r[3], 0);
    if (plen) ST32(plen, 4);
    c->r[0] = 0;
}
void hlen_sceNetListen(CPU *c) { if (!sock_get(c->r[0])) net_error(c, E_BADF); else c->r[0] = 0; }
static void sock_send(CPU *c) {                /* (s, msg, len, flags, ...) */
    if (!sock_get(c->r[0])) net_error(c, E_BADF); else c->r[0] = c->r[2];
}
void hlen_sceNetSendto(CPU *c) { net_trace("sceNetSendto", "dibuang"); sock_send(c); }
void hlen_sceNetSend(CPU *c) { net_trace("sceNetSend", "dibuang"); sock_send(c); }
/* menunggu data yang tidak akan datang: selesai bila socket dibatalkan, ditutup, di-shutdown, atau waktu habis */
static void sock_wait_input(CPU *c, int dont_wait) {
    pthread_mutex_lock(&net_lock);
    Sock *s = sock_get(c->r[0]);
    if (!s) { pthread_mutex_unlock(&net_lock); net_error(c, E_BADF); return; }
    const uint32_t serial = s->serial, aborts = s->aborts, timeout = s->rcvtimeo_us;
    struct timespec dl;
    if (timeout) deadline_in(&dl, timeout);
    uint32_t e = 0; int eof = 0;
    for (;;) {
        if (!s->used || s->serial != serial) { e = E_BADF; break; }
        if (s->aborts != aborts || s->sticky_abort) { e = E_INTR; break; }
        if (s->shut_rd) { eof = 1; break; }
        if (s->nonblock || dont_wait) { e = E_AGAIN; break; }
        if (!timeout) pthread_cond_wait(&net_cv, &net_lock);
        else if (pthread_cond_timedwait(&net_cv, &net_lock, &dl) == ETIMEDOUT) { e = E_AGAIN; break; }
    }
    pthread_mutex_unlock(&net_lock);
    if (eof) c->r[0] = 0; else net_error(c, e);
}
void hlen_sceNetRecv(CPU *c) { net_trace("sceNetRecv", "tanpa data"); sock_wait_input(c, (c->r[3] & 0x80) != 0); }
void hlen_sceNetRecvfrom(CPU *c) { net_trace("sceNetRecvfrom", "tanpa data"); sock_wait_input(c, (c->r[3] & 0x80) != 0); }
void hlen_sceNetAccept(CPU *c) { net_trace("sceNetAccept", "tanpa data"); sock_wait_input(c, 0); }
static void sock_change(CPU *c, int what) {    /* 0 tutup, 1 shutdown, 2 batalkan */
    pthread_mutex_lock(&net_lock);
    Sock *s = sock_get(c->r[0]);
    if (!s) { pthread_mutex_unlock(&net_lock); net_error(c, E_BADF); return; }
    if (what == 0) s->used = 0;
    else if (what == 1) { if (c->r[1] != 1) s->shut_rd = 1; }
    else { s->aborts++; if (c->r[1] & 1) s->sticky_abort = 1; }
    pthread_cond_broadcast(&net_cv);
    pthread_mutex_unlock(&net_lock);
    c->r[0] = 0;
}
void hlen_sceNetSocketClose(CPU *c) { net_trace("sceNetSocketClose", "tiruan"); sock_change(c, 0); }
void hlen_sceNetShutdown(CPU *c) { net_trace("sceNetShutdown", "tiruan"); sock_change(c, 1); }
void hlen_sceNetSocketAbort(CPU *c) { net_trace("sceNetSocketAbort", "tiruan"); sock_change(c, 2); }

/* epoll: socket tiruan selalu siap menulis, tidak pernah siap membaca. SceNetEpollEvent 32 byte: events, reserved,
   system[16], data[8] (vita-headers). */
static Epoll *epoll_get(uint32_t id) { return id > 0 && id <= MAX_EPOLL && epolls[id - 1].used ? &epolls[id - 1] : NULL; }
void hlen_sceNetEpollCreate(CPU *c) {
    pthread_mutex_lock(&net_lock);
    for (uint32_t i = 0; i < MAX_EPOLL; i++) if (!epolls[i].used) {
        memset(&epolls[i], 0, sizeof epolls[i]); epolls[i].used = 1;
        pthread_mutex_unlock(&net_lock);
        c->r[0] = i + 1; return;
    }
    pthread_mutex_unlock(&net_lock);
    net_error(c, E_NETDOWN);
}
void hlen_sceNetEpollControl(CPU *c) {         /* (eid, op 1 tambah 2 ubah 3 hapus, id, event*) */
    pthread_mutex_lock(&net_lock);
    Epoll *p = epoll_get(c->r[0]);
    if (!p) { pthread_mutex_unlock(&net_lock); net_error(c, E_BADF); return; }
    const int op = (int)c->r[1], sock = (int)c->r[2]; const uint32_t ev = c->r[3];
    int slot = -1, spare = -1;
    for (int i = 0; i < MAX_WATCH; i++) {
        if (p->watch[i].used && p->watch[i].sock == sock) slot = i;
        else if (!p->watch[i].used && spare < 0) spare = i;
    }
    if (op == 3) { if (slot >= 0) p->watch[slot].used = 0; }
    else if (ev) {
        if (slot < 0) slot = spare;
        if (slot >= 0) { p->watch[slot].used = 1; p->watch[slot].sock = sock; p->watch[slot].events = LD32(ev); memcpy(p->watch[slot].data, MEM + ev + 0x18, 8); }
    }
    pthread_cond_broadcast(&net_cv);
    pthread_mutex_unlock(&net_lock);
    c->r[0] = 0;
}
void hlen_sceNetEpollWait(CPU *c) {            /* (eid, events*, maxevents, timeout_us; negatif = tanpa batas) */
    const uint32_t eid = c->r[0], out = c->r[1]; const int max = (int)c->r[2], timeout = (int)c->r[3];
    struct timespec dl;
    if (timeout > 0) deadline_in(&dl, (uint32_t)timeout);
    int count = 0;
    pthread_mutex_lock(&net_lock);
    for (;;) {
        Epoll *p = epoll_get(eid);
        if (!p) { pthread_mutex_unlock(&net_lock); net_error(c, E_BADF); return; }
        for (int i = 0; i < MAX_WATCH && count < max; i++) {
            if (!p->watch[i].used || !(p->watch[i].events & 2) || !sock_get((uint32_t)p->watch[i].sock)) continue;
            const uint32_t at = out + 32u * (uint32_t)count++;
            memset(MEM + at, 0, 32); ST32(at, 2); memcpy(MEM + at + 0x18, p->watch[i].data, 8);
        }
        if (count || !timeout) break;
        if (timeout < 0) pthread_cond_wait(&net_cv, &net_lock);
        else if (pthread_cond_timedwait(&net_cv, &net_lock, &dl) == ETIMEDOUT) break;
    }
    pthread_mutex_unlock(&net_lock);
    if (count) usleep(1000);   /* cegah putaran tanpa jeda bila minat tulis tidak pernah dicabut */
    c->r[0] = (uint32_t)count;
}
void hlen_sceNetEpollDestroy(CPU *c) {
    pthread_mutex_lock(&net_lock);
    Epoll *p = epoll_get(c->r[0]);
    if (p) p->used = 0;
    pthread_cond_broadcast(&net_cv);
    pthread_mutex_unlock(&net_lock);
    if (p) c->r[0] = 0; else net_error(c, E_BADF);
}

/* urutan byte dan alamat */
static uint32_t swap32(uint32_t v) { return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24); }
void hlen_sceNetHtonl(CPU *c) { c->r[0] = swap32(c->r[0]); }
void hlen_sceNetNtohl(CPU *c) { c->r[0] = swap32(c->r[0]); }
void hlen_sceNetNtohs(CPU *c) { const uint16_t v = (uint16_t)c->r[0]; c->r[0] = (uint16_t)((v << 8) | (v >> 8)); }
void hlen_sceNetInetPton(CPU *c) {             /* (af, src, dst) */
    unsigned a, b, d, e; char extra;
    if (!c->r[1] || !c->r[2] || sscanf(GSTR(c->r[1]), "%u.%u.%u.%u%c", &a, &b, &d, &e, &extra) != 4 || a > 255 || b > 255 || d > 255 || e > 255) { c->r[0] = 0; return; }
    uint8_t *to = MEM + c->r[2];
    to[0] = a; to[1] = b; to[2] = d; to[3] = e;
    c->r[0] = 1;
}
void hlen_sceNetInetNtop(CPU *c) {             /* (af, src, dst, size) */
    if (!c->r[1] || !c->r[2] || !c->r[3]) { c->r[0] = 0; return; }
    const uint8_t *from = MEM + c->r[1];
    snprintf((char *)MEM + c->r[2], c->r[3], "%u.%u.%u.%u", from[0], from[1], from[2], from[3]);
    c->r[0] = c->r[2];
}
OK(sceNetResolverCreate) OK(sceNetResolverDestroy)
void hlen_sceNetResolverStartNtoa(CPU *c) { net_trace("sceNetResolverStartNtoa", "offline"); net_error(c, E_NETDOWN); }
/* 0x689B9D7D (SceNetInternal): tidak dikenal, juga tidak ada di Vita3K; dipanggil adhoc_matching, hasilnya tidak dipakai */
void hlen_nid_SceNetInternal_689B9D7D(CPU *c) { c->r[0] = 0; }

/* SceNetCtl: state DISCONNECTED = 0 */
OK(sceNetCtlInit) OK(sceNetCtlTerm) OK(sceNetCtlCheckCallback)
static uint32_t adhoc_state;   /* 3 sesudah dialog cek jaringan, seperti Vita3K; callback adhoc belum dipanggil */
void hlen_sceNetCtlAdhocDisconnect(CPU *c) { net_trace("sceNetCtlAdhocDisconnect", "sukses"); adhoc_state = 0; c->r[0] = 0; }
static void out_zero(CPU *c, int reg) { if (!c->r[reg]) { c->r[0] = NET_ERR_DOWN; return; } ST32(c->r[reg], 0); c->r[0] = 0; }
void hlen_sceNetCtlInetGetState(CPU *c) { out_zero(c, 0); }
void hlen_sceNetCtlAdhocGetState(CPU *c) { net_trace("sceNetCtlAdhocGetState", adhoc_state ? "terhubung" : "terputus"); if (!c->r[0]) RET(NET_ERR_DOWN); ST32(c->r[0], adhoc_state); RET(0); }
/* tidak ada pemain lain: daftar kosong; alamat sendiri = 127.0.0.1 */
void hlen_sceNetCtlAdhocGetPeerList(CPU *c) { net_trace("sceNetCtlAdhocGetPeerList", "kosong"); out_zero(c, 0); }
void hlen_sceNetCtlAdhocGetInAddr(CPU *c) { net_trace("sceNetCtlAdhocGetInAddr", "127.0.0.1"); if (!c->r[0]) RET(NET_ERR_DOWN); ST32(c->r[0], 0x0100007Fu); RET(0); }
void hlen_sceNetCtlInetRegisterCallback(CPU *c) { out_zero(c, 2); }   /* (func, arg, int *cid); callback tidak pernah dipanggil */
void hlen_sceNetCtlAdhocRegisterCallback(CPU *c) { out_zero(c, 2); }
OFF(sceNetCtlInetGetResult) OFF(sceNetCtlInetGetInfo) OFF(sceNetCtlGetNatInfo)

/* SceSsl / SceHttp */
OK(sceSslInit) OK(sceSslTerm) OK(sceHttpInit) OK(sceHttpTerm)
OFF(sceHttpCreateTemplate) OFF(sceHttpDeleteTemplate) OFF(sceHttpCreateConnectionWithURL) OFF(sceHttpDeleteConnection)
OFF(sceHttpCreateRequestWithURL) OFF(sceHttpDeleteRequest) OFF(sceHttpSendRequest) OFF(sceHttpGetStatusCode) OFF(sceHttpUriEscape)

/* SceVoice: inisialisasi dan pengaturan sukses tanpa suara; data/info tidak tersedia */
OK(sceVoiceInit) OK(sceVoiceEnd) OK(sceVoiceStart) OK(sceVoiceStop) OK(sceVoiceDeletePort) OK(sceVoiceConnectIPortToOPort) OK(sceVoiceSetMuteFlagAll)
void hlen_sceVoiceCreatePort(CPU *c) { static uint32_t next = 1; if (!c->r[0]) RET(NET_ERR_DOWN); ST32(c->r[0], next++); RET(0); }
OFF(sceVoiceGetPortInfo) OFF(sceVoiceGetMuteFlag) OFF(sceVoiceReadFromOPort) OFF(sceVoiceWriteToIPort)

/* SceLibRudp: inisialisasi dan penutupan sukses (game memanggil sceRudpEnd saat membereskan jaringan; tanpanya
   aplikasi berhenti di Switch); operasi pada koneksi mengembalikan error offline. */
OK(sceRudpInit) OK(sceRudpEnd) OK(sceRudpSetEventHandler) OK(sceRudpEnableInternalIOThread)
OFF(sceRudpBind) OFF(sceRudpCreateContext) OFF(sceRudpGetContextStatus) OFF(sceRudpGetNumberOfPacketsToRead) OFF(sceRudpGetOption)
OFF(sceRudpGetSizeReadable) OFF(sceRudpGetSizeWritable) OFF(sceRudpGetStatus) OFF(sceRudpInitiate) OFF(sceRudpPollControl)
OFF(sceRudpPollCreate) OFF(sceRudpPollWait) OFF(sceRudpRead) OFF(sceRudpSetMaxSegmentSize) OFF(sceRudpSetOption)
OFF(sceRudpTerminate) OFF(sceRudpWrite)

/* SceNearUtil */
OK(sceNearInitialize) OK(sceNearFinalize)
OFF(sceNearOpenReceivedGiftData) OFF(sceNearSetGift) OFF(sceNearReadDiscoveredGiftImage) OFF(sceNearCloseReceivedGiftData) OFF(sceNearGetNewNeighbors)
OFF(sceNearGetDiscoveredGiftInfo) OFF(sceNearCloseDiscoveredGiftImage) OFF(sceNearGetDiscoveredGiftStatus) OFF(sceNearGetNeighbors) OFF(sceNearGetMyStatus)
OFF(sceNearReadReceivedGiftData) OFF(sceNearLaunchNearAppForDownload) OFF(sceNearGetLastNeighborFoundDateTime) OFF(sceNearGetRecentNeighbors)
OFF(sceNearGetDiscoveredGiftSender) OFF(sceNearLaunchNearAppForUpdate) OFF(sceNearOpenDiscoveredGiftImage)

/* SceNetAdhocMatching: sukses tanpa lawan, seperti Vita3K (id 0, anggota 0) */
OK(sceNetAdhocMatchingInit) OK(sceNetAdhocMatchingTerm)
OK(sceNetAdhocMatchingCreate) OK(sceNetAdhocMatchingDelete) OK(sceNetAdhocMatchingStart) OK(sceNetAdhocMatchingStop) OK(sceNetAdhocMatchingSetHelloOpt)
OK(sceNetAdhocMatchingSendData) OK(sceNetAdhocMatchingSelectTarget) OK(sceNetAdhocMatchingCancelTargetWithOpt)
void hlen_sceNetAdhocMatchingGetMembers(CPU *c) { net_trace("sceNetAdhocMatchingGetMembers", "kosong"); out_zero(c, 1); }

/* dialog cek jaringan: langsung selesai dengan hasil OK (0), seperti Vita3K. Result: int32 result + reserved. */
static uint32_t nc_status;
void hlen_sceNetCheckDialogInit(CPU *c) { net_trace("sceNetCheckDialogInit", "mulai"); if (nc_status) RET(DLG_ERR_BUSY); nc_status = 2; adhoc_state = 3; RET(0); }
void hlen_sceNetCheckDialogGetStatus(CPU *c) { RET(nc_status); }
void hlen_sceNetCheckDialogAbort(CPU *c) { if (!nc_status) RET(DLG_ERR_NOT_IN_USE); RET(0); }
void hlen_sceNetCheckDialogGetResult(CPU *c) { net_trace("sceNetCheckDialogGetResult", "OK"); if (nc_status != 2) RET(DLG_ERR_NOT_DONE); ST32(c->r[0], 0); RET(0); }
void hlen_sceNetCheckDialogTerm(CPU *c) { net_trace("sceNetCheckDialogTerm", "tutup"); if (!nc_status) RET(DLG_ERR_NOT_IN_USE); nc_status = 0; RET(0); }
