/* hle_toukiden.c — HLE yang dipakai Toukiden 2 dan belum ada di basis Senran.
   Tanda tangan mengikuti vita-headers psp2/display.h. SceAudiodec di sini BISU (sukses tanpa sampel). */
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include "hle_util.h"
#include "guest_io.h"

#define RET0(n) void hlen_##n(CPU *c) { c->r[0] = 0; }

void hlen_sceDisplayGetRefreshRate(CPU *c) { float f = 59.94005f; uint32_t u; memcpy(&u, &f, 4); ST32(c->r[0], u); c->r[0] = 0; }
void hlen_sceDisplayGetVcount(CPU *c) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    c->r[0] = (uint32_t)(t.tv_sec * 60 + t.tv_nsec / 16683350);
}
void hlen_sceDisplayWaitSetFrameBufCB(CPU *c) { usleep(16683); c->r[0] = 0; }
void hlen_sceDisplayWaitSetFrameBufMultiCB(CPU *c) { usleep(16683); c->r[0] = 0; }

RET0(sceAudiodecInitLibrary) RET0(sceAudiodecTermLibrary) RET0(sceAudiodecCreateDecoder) RET0(sceAudiodecDeleteDecoder)
RET0(sceAudiodecDecode) RET0(sceAudiodecClearContext) RET0(sceAudiodecGetInternalError)

/* tidak dipakai layanan online/layar sentuh tambahan */
RET0(sceNpBasicRegisterInGameDataMessageHandler) RET0(sceNpBasicUnregisterInGameDataMessageHandler)
RET0(sceTouchGetPixelDensity2)

/* ---- SceIofilemgr yang belum ada di basis Senran */
static uint32_t io_ret(int r) { return r < 0 ? 0x80010000u | (uint32_t)errno : 0; }
static const char *host_path(uint32_t g, char *p, size_t cap) { hle_map_path(GSTR(g), p, cap); return p; }
void hlen_sceIoMkdir(CPU *c) { char p[1024]; c->r[0] = io_ret(mkdir(host_path(c->r[0], p, sizeof p), 0777)); }
void hlen_sceIoRemove(CPU *c) { char p[1024]; c->r[0] = io_ret(unlink(host_path(c->r[0], p, sizeof p))); }
void hlen_sceIoRmdir(CPU *c) { char p[1024]; c->r[0] = io_ret(rmdir(host_path(c->r[0], p, sizeof p))); }
void hlen_sceIoRename(CPU *c) {
    char a[1024], b[1024]; c->r[0] = io_ret(rename(host_path(c->r[0], a, sizeof a), host_path(c->r[1], b, sizeof b)));
}
RET0(sceIoSync) RET0(sceIoChstat)
void hlen_sceIoPwrite(CPU *c) {  /* (fd, buf, size, SceOff @stack); lewat buffer perantara (lihat guest_io.h) */
    int fd = hle_host_fd(c->r[0]); if (fd < 0) { c->r[0] = 0x80010000u | EBADF; return; }
    uint64_t off = (uint64_t)STACK_ARG(c, 0) | ((uint64_t)STACK_ARG(c, 1) << 32);
    off_t old = lseek(fd, 0, SEEK_CUR);
    if (lseek(fd, (off_t)off, SEEK_SET) < 0) { c->r[0] = 0x80010000u | (uint32_t)errno; return; }
    ssize_t n = guest_write(fd, MEM + c->r[1], c->r[2]);
    c->r[0] = n < 0 ? 0x80010000u | (uint32_t)errno : (uint32_t)n;
    lseek(fd, old, SEEK_SET);
}

/* ---- direktori. SceIoDirent 0x160: SceIoStat 0x58, d_name[256] @0x58 */
#include <dirent.h>
#define MAX_DIR 32
static DIR *dirs[MAX_DIR]; static char dirpath[MAX_DIR][1024];
void hlen_sceIoDopen(CPU *c) {
    char p[1024]; hle_map_path(GSTR(c->r[0]), p, sizeof p);
    DIR *d = opendir(p);
    if (!d) { c->r[0] = (0x80010000u | (uint32_t)(errno)); return; }
    for (int i = 0; i < MAX_DIR; i++) if (!dirs[i]) { dirs[i] = d; snprintf(dirpath[i], 1024, "%s", p); c->r[0] = 0x20000u + (uint32_t)i; return; }
    closedir(d); c->r[0] = (0x80010000u | (uint32_t)(EMFILE));
}
void hlen_sceIoDread(CPU *c) {
    uint32_t i = c->r[0] - 0x20000u, out = c->r[1];
    if (i >= MAX_DIR || !dirs[i]) { c->r[0] = (0x80010000u | (uint32_t)(EBADF)); return; }
    struct dirent *e;
    do e = readdir(dirs[i]); while (e && (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")));
    if (!e) { c->r[0] = 0; return; }
    char p[1300]; snprintf(p, sizeof p, "%s/%s", dirpath[i], e->d_name);
    struct stat st; if (stat(p, &st)) memset(&st, 0, sizeof st);
    memset(MEM + out, 0, 0x160);
    ST32(out, (S_ISDIR(st.st_mode) ? 0x1000u : 0x2000u) | 0x01FFu);
    ST32(out + 8, (uint32_t)st.st_size); ST32(out + 12, (uint32_t)((uint64_t)st.st_size >> 32));
    snprintf((char *)MEM + out + 0x58, 256, "%s", e->d_name);
    c->r[0] = 1;
}
void hlen_sceIoDclose(CPU *c) {
    uint32_t i = c->r[0] - 0x20000u;
    if (i >= MAX_DIR || !dirs[i]) { c->r[0] = (0x80010000u | (uint32_t)(EBADF)); return; }
    closedir(dirs[i]); dirs[i] = NULL; c->r[0] = 0;
}
