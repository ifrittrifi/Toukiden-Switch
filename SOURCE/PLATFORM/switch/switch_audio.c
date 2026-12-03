/* switch_audio.c — keluaran audio: tiap port SceAudio punya antrean 48 kHz stereo; satu thread mencampurnya ke audout.
   switch_audio_push memblok selama antrean port masih penuh, sehingga laju game mengikuti perangkat audio. */
#include <switch.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <malloc.h>

#define PORTS 8
#define RING 16384          /* frame, pangkat dua */
#define OUT_FRAMES 1024     /* 4096 byte: kelipatan 0x1000 seperti syarat audout */
#define NBUF 3
#define CUSHION (OUT_FRAMES * 2)   /* cadangan antrean di atas satu buffer keluaran (±43 ms) agar tidak putus-putus */
#define AUDIO_PRIO 0x2B            /* sedikit di atas prioritas bawaan 0x2C: thread audio tidak menunggu thread game/render */

typedef struct { int16_t pcm[RING * 2]; uint32_t rd, wr; int vol[2]; uint64_t phase; int16_t last[2]; int playing; } Queue;
static Queue q[PORTS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t space = PTHREAD_COND_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static int ok;
static unsigned underruns;   /* buffer keluaran yang tidak terisi penuh saat port sedang berbunyi */

static int16_t clamp16(int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static void mix(int16_t *out) {
    static int32_t acc[OUT_FRAMES * 2];
    memset(acc, 0, sizeof acc);
    pthread_mutex_lock(&lock);
    for (int p = 0; p < PORTS; p++) {
        Queue *s = &q[p];
        uint32_t n = s->wr - s->rd;
        /* mulai (atau mulai lagi setelah kehabisan) hanya bila cadangan sudah cukup, agar tidak terpotong-potong */
        if (!s->playing) { if (n < OUT_FRAMES * 2) continue; s->playing = 1; }
        if (n < OUT_FRAMES) { underruns++; s->playing = 0; } else n = OUT_FRAMES;
        for (uint32_t i = 0; i < n; i++, s->rd++)
            for (int ch = 0; ch < 2; ch++) acc[2 * i + ch] += (s->pcm[2 * (s->rd % RING) + ch] * s->vol[ch]) >> 15;
    }
    pthread_cond_broadcast(&space);
    pthread_mutex_unlock(&lock);
    for (int i = 0; i < OUT_FRAMES * 2; i++) out[i] = clamp16(acc[i]);
}
static void *mixer(void *arg) {
    (void)arg;
    static AudioOutBuffer buf[NBUF];
    for (int i = 0; i < NBUF; i++) {
        void *m = memalign(0x1000, OUT_FRAMES * 4); memset(m, 0, OUT_FRAMES * 4);
        buf[i].buffer = m; buf[i].buffer_size = OUT_FRAMES * 4; buf[i].data_size = OUT_FRAMES * 4;
        armDCacheFlush(m, OUT_FRAMES * 4);
        audoutAppendAudioOutBuffer(&buf[i]);
    }
    svcSetThreadPriority(CUR_THREAD_HANDLE, AUDIO_PRIO);
    extern void switch_spread_thread(const char *role, int preferred);
    switch_spread_thread("mixer audio", 2);
    unsigned played = 0, reported = 0;
    for (;;) {
        if (!(++played % 470) && underruns != reported) {   /* ±10 detik */
            reported = underruns; fprintf(stderr, "[audio] antrean kehabisan %u kali\n", reported);
        }
        AudioOutBuffer *done = NULL; u32 count = 0;
        if (R_FAILED(audoutWaitPlayFinish(&done, &count, UINT64_MAX)) || !done) { svcSleepThread(1000000); continue; }
        mix(done->buffer);
        armDCacheFlush(done->buffer, OUT_FRAMES * 4);
        audoutAppendAudioOutBuffer(done);
    }
    return NULL;
}
static void start(void) {
    for (int p = 0; p < PORTS; p++) q[p].vol[0] = q[p].vol[1] = 32768;
    Result r = audoutInitialize();
    if (R_SUCCEEDED(r)) r = audoutStartAudioOut();
    if (R_FAILED(r)) { fprintf(stderr, "[audio] audout gagal: 0x%x\n", r); return; }
    pthread_t t; ok = !pthread_create(&t, NULL, mixer, NULL);
    fprintf(stderr, "[audio] keluaran Switch %s\n", ok ? "aktif" : "gagal membuat thread");
}

void switch_audio_open(int port) {
    pthread_once(&once, start);
    pthread_mutex_lock(&lock);
    memset(&q[port], 0, sizeof q[port]); q[port].vol[0] = q[port].vol[1] = 32768;
    pthread_mutex_unlock(&lock);
}
void switch_audio_volume(int port, int flags, int left, int right) {   /* 32768 = 0 dB; flag 1 = kiri, 2 = kanan */
    pthread_mutex_lock(&lock);
    if (flags & 1) q[port].vol[0] = left;
    if (flags & 2) q[port].vol[1] = right;
    pthread_mutex_unlock(&lock);
}
/* return 0 bila audio Switch tidak aktif (pemanggil memakai jeda waktu) */
int switch_audio_push(int port, const int16_t *src, uint32_t frames, uint32_t ch, uint32_t freq) {
    if (!ok) return 0;
    Queue *s = &q[port];
    const uint32_t out_len = (uint32_t)((uint64_t)frames * 48000u / freq) + 1;
    uint32_t limit = out_len + CUSHION;
    if (limit + out_len >= RING) limit = RING > out_len + CUSHION + 1 ? RING - out_len - 1 : CUSHION;
    static __thread int boosted;
    if (!boosted) { boosted = 1; svcSetThreadPriority(CUR_THREAD_HANDLE, AUDIO_PRIO); }
    pthread_mutex_lock(&lock);
    while (s->wr - s->rd > limit) pthread_cond_wait(&space, &lock);
    const uint64_t step = ((uint64_t)freq << 32) / 48000u;   /* resampling linear ke 48 kHz */
    while ((s->phase >> 32) < frames) {
        const uint32_t i = (uint32_t)(s->phase >> 32); const int64_t t = (int64_t)(s->phase & 0xFFFFFFFFu);
        for (int c = 0; c < 2; c++) {
            const int sc = ch == 2 ? c : 0;
            const int a = i ? src[(i - 1) * ch + sc] : s->last[c], b = src[i * ch + sc];
            s->pcm[2 * (s->wr % RING) + c] = (int16_t)(a + (int)(((int64_t)(b - a) * t) >> 32));
        }
        s->wr++; s->phase += step;
        if (s->wr - s->rd >= RING) break;
    }
    s->phase = (s->phase >> 32) >= frames ? s->phase - ((uint64_t)frames << 32) : 0;
    if (frames) for (int c = 0; c < 2; c++) s->last[c] = src[(frames - 1) * ch + (ch == 2 ? c : 0)];
    pthread_mutex_unlock(&lock);
    return 1;
}
