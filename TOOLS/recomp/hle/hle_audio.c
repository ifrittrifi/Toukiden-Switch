/* hle_audio.c — SceAudioOut/SceAudioIn di host.
   Konstanta: vita-headers psp2/audioout.h; kode error dan perilaku: Vita3K SceAudio (GPL-2.0, commit 3220343).
   Host tidak memutar suara: Output diberi jeda sesuai waktu nyata, dan dengan SENRAN_AUDIO_DUMP=<folder>
   PCM mentah (S16, sebelum volume port) direkam ke port<N>.wav. */
#include "recomp_funcs.h"
#include "hle_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <pthread.h>

#ifdef __SWITCH__
void switch_audio_open(int port);
void switch_audio_volume(int port, int flags, int left, int right);
int switch_audio_push(int port, const int16_t *src, uint32_t frames, uint32_t ch, uint32_t freq);
#endif

#define RET(v) do { c->r[0] = (uint32_t)(v); return; } while (0)
#define ERR_INVALID_PORT   0x80260003u
#define ERR_PORT_FULL      0x80260005u
#define ERR_INVALID_SIZE   0x80260006u
#define ERR_INVALID_FORMAT 0x80260007u
#define ERR_INVALID_FREQ   0x80260008u
#define MAX_PORT 8

typedef struct { int used; uint32_t len, freq, ch; uint64_t next_ns, frames; FILE *wav; } Port;
static Port ports[MAX_PORT];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Port *get_port(uint32_t id) { return (id >= 1 && id <= MAX_PORT && ports[id - 1].used) ? &ports[id - 1] : NULL; }

static void wav_header(FILE *f, uint32_t freq, uint32_t ch, uint32_t bytes) {
    uint32_t v32; uint16_t v16;
#define W32(x) do { v32 = (x); fwrite(&v32, 4, 1, f); } while (0)
#define W16(x) do { v16 = (x); fwrite(&v16, 2, 1, f); } while (0)
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); W32(36 + bytes); fwrite("WAVEfmt ", 1, 8, f); W32(16); W16(1); W16(ch); W32(freq); W32(freq * ch * 2); W16(ch * 2); W16(16);
    fwrite("data", 1, 4, f); W32(bytes);
    fseek(f, 0, SEEK_END);
}
static void wav_sync(Port *p) { if (p->wav) { wav_header(p->wav, p->freq, p->ch, (uint32_t)(p->frames * p->ch * 2)); fflush(p->wav); } }
static void wav_close_all(void) { for (int i = 0; i < MAX_PORT; i++) if (ports[i].wav) { wav_sync(&ports[i]); } }

void hlen_sceAudioOutOpenPort(CPU *c) {   /* (type, len, freq, mode: 0 mono, 1 stereo) */
    uint32_t len = c->r[1], freq = c->r[2], mode = c->r[3];
    if (!len || len > 65472 || (len & 63)) RET(ERR_INVALID_SIZE);
    if (freq < 8000 || freq > 48000) RET(ERR_INVALID_FREQ);
    if (mode > 1) RET(ERR_INVALID_FORMAT);
    pthread_mutex_lock(&lock);
    for (int i = 0; i < MAX_PORT; i++) if (!ports[i].used) {
        Port *p = &ports[i]; memset(p, 0, sizeof *p); p->used = 1; p->len = len; p->freq = freq; p->ch = mode + 1;
        const char *dir = getenv("SENRAN_AUDIO_DUMP");
        if (dir) {
            static int hooked; if (!hooked) { hooked = 1; atexit(wav_close_all); }
            char path[1024]; snprintf(path, sizeof path, "%s/port%d.wav", dir, i + 1);
            p->wav = fopen(path, "wb"); if (p->wav) wav_header(p->wav, freq, p->ch, 0);
        }
        pthread_mutex_unlock(&lock);
#ifdef __SWITCH__
        switch_audio_open(i);
#endif
        fprintf(stderr, "[audio] port %d: tipe %u, %u sampel, %u Hz, %u kanal\n", i + 1, c->r[0], len, freq, p->ch);
        RET(i + 1);
    }
    pthread_mutex_unlock(&lock); RET(ERR_PORT_FULL);
}
void hlen_sceAudioOutReleasePort(CPU *c) {
    pthread_mutex_lock(&lock);
    Port *p = get_port(c->r[0]);
    if (p) { wav_sync(p); if (p->wav) fclose(p->wav); p->wav = NULL; p->used = 0; }
    pthread_mutex_unlock(&lock);
    RET(p ? 0 : ERR_INVALID_PORT);
}
void hlen_sceAudioOutOutput(CPU *c) {     /* (port, buf): blok sampai buffer sebelumnya habis diputar; buf NULL = tunggu saja */
    pthread_mutex_lock(&lock);
    Port *p = get_port(c->r[0]);
    if (!p) { pthread_mutex_unlock(&lock); RET(ERR_INVALID_PORT); }
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec, wake = p->next_ns;
    uint32_t len = p->len, buf = c->r[1];
#ifdef __SWITCH__
    {
        const uint32_t ch = p->ch, freq = p->freq; const int idx = (int)(p - ports);
        pthread_mutex_unlock(&lock);
        if (buf && switch_audio_push(idx, (const int16_t *)(MEM + buf), len, ch, freq)) RET(len);
        pthread_mutex_lock(&lock);
    }
#endif
    if (buf) {
        p->next_ns = (wake > now ? wake : now) + (uint64_t)len * 1000000000u / p->freq;
        if (p->wav) { fwrite(MEM + buf, 2u * p->ch, len, p->wav); p->frames += len; if (!(p->frames / len % 64)) wav_sync(p); }
    }
    pthread_mutex_unlock(&lock);
    if (wake > now) { struct timespec d = { (time_t)((wake - now) / 1000000000u), (long)((wake - now) % 1000000000u) }; nanosleep(&d, NULL); }
    RET(buf ? len : 0);
}
void hlen_sceAudioOutSetVolume(CPU *c) {   /* (port, flag channel, int vol[2]) */
    if (!get_port(c->r[0])) RET(ERR_INVALID_PORT);
#ifdef __SWITCH__
    if (c->r[2]) switch_audio_volume((int)c->r[0] - 1, (int)c->r[1], (int)LD32(c->r[2]), (int)LD32(c->r[2] + 4));
#endif
    RET(0);
}
void hlen_sceAudioOutGetAdopt(CPU *c) { RET(1); }
/* mikrofon tidak tersedia */
void hlen_sceAudioInGetAdopt(CPU *c) { RET(0); }
void hlen_sceAudioInGetStatus(CPU *c) { RET(0); }
