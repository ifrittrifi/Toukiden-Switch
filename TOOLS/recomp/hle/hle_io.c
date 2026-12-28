/* hle_io.c — SceIofilemgr + printf/format guest.
   Jalur: "app0:" → $SENRAN_GAME_ROOT (folder dump), selain itu → $SENRAN_DATA_ROOT/<device>/... */
#include "recomp_funcs.h"
#include "hle_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <ctype.h>
#include "guest_io.h"
uint8_t *hle_cheat_overlay(const char *path);   /* hle_cheat.c */
void hle_cheat_patch(const uint8_t *overlay, uint64_t off, uint8_t *dst, size_t n);
static int trace_io(void) { static int t = -1; if (__builtin_expect(t < 0, 0)) t = getenv("SENRAN_TRACE_IO") != NULL; return t; }   /* getenv sekali saja */

void hle_map_path(const char *g, char *out, size_t cap) {
    const char *root = getenv("SENRAN_GAME_ROOT"); if (!root) root = "PCSE00940";
    const char *data = getenv("SENRAN_DATA_ROOT"); if (!data) data = "./data";
    if (!strncmp(g, "app0:", 5)) { const char *p = g + 5; while (*p == '/') p++; snprintf(out, cap, "%s/%s", root, p); return; }
    const char *col = strchr(g, ':');
    /* savedata0:/addcont0: bisa diarahkan ke folder sendiri (tata letak kartu SD Switch) */
    if (col) {
        const char *own = NULL;
        if (col - g == 9 && !strncmp(g, "savedata0", 9)) own = getenv("SENRAN_SAVEDATA");
        else if (col - g == 8 && !strncmp(g, "addcont0", 8)) own = getenv("SENRAN_ADDCONT");
        if (own) { const char *p = col + 1; while (*p == '/') p++; snprintf(out, cap, "%s/%s", own, p); return; }
    }
    if (col) { snprintf(out, cap, "%s/%.*s/%s", data, (int)(col - g), g, col[1] == '/' ? col + 2 : col + 1); return; }
    snprintf(out, cap, "%s/%s", root, g);
}

/* flag Vita (psp2/io/fcntl.h): RDONLY 1, WRONLY 2, RDWR 3, APPEND 0x100, CREAT 0x200, TRUNC 0x400, EXCL 0x800 */
static int conv_flags(uint32_t f) {
    int r = (f & 3) == 3 ? O_RDWR : (f & 2) ? O_WRONLY : O_RDONLY;
    if (f & 0x100) r |= O_APPEND; if (f & 0x200) r |= O_CREAT; if (f & 0x400) r |= O_TRUNC; if (f & 0x800) r |= O_EXCL;
    return r;
}
/* SCE_ERROR_ERRNO_ENOENT = 0x80010002 dst. (psp2/kernel/error.h: 0x80010000 | errno) */
static uint32_t sce_errno(int e) { return 0x80010000u | (uint32_t)e; }

#define MAX_FD 256
static int fds[MAX_FD];
static uint8_t *fd_overlay[MAX_FD];   /* isi save yang dicurangi (hanya di memori), NULL = berkas asli */
void hlen_sceIoOpen(CPU *c) {      /* sceIoOpen(path, flags, mode) */
    char p[1024]; hle_map_path(GSTR(c->r[0]), p, sizeof p);
    uint8_t *ov = (c->r[1] & 3) == 1 ? hle_cheat_overlay(p) : NULL;   /* hanya baca: isi save dicurangi di memori */
    int fd = open(p, conv_flags(c->r[1]), 0666);
    if (trace_io()) fprintf(stderr, "[io] open %s -> %d\n", GSTR(c->r[0]), fd);
    if (fd < 0) { int e = errno; free(ov); fprintf(stderr, "[io] gagal open %s (errno %d)\n", GSTR(c->r[0]), e); c->r[0] = sce_errno(e); return; }
    for (int i = 1; i < MAX_FD; i++) if (!fds[i]) { fds[i] = fd + 1; fd_overlay[i] = ov; c->r[0] = 0x10000u + (uint32_t)i; return; }
    close(fd); free(ov); c->r[0] = sce_errno(EMFILE);
}
static int hfd(uint32_t g) { uint32_t i = g - 0x10000u; return (i < MAX_FD && fds[i]) ? fds[i] - 1 : -1; }
int hle_host_fd(uint32_t g) { return hfd(g); }
void hlen_sceIoClose(CPU *c) { int fd = hfd(c->r[0]); if (fd < 0) { c->r[0] = sce_errno(EBADF); return; } close(fd); free(fd_overlay[c->r[0] - 0x10000u]); fd_overlay[c->r[0] - 0x10000u] = NULL; fds[c->r[0] - 0x10000u] = 0; c->r[0] = 0; }
static uint8_t *overlay_of(uint32_t g) { uint32_t i = g - 0x10000u; return i < MAX_FD ? fd_overlay[i] : NULL; }
void hlen_sceIoRead(CPU *c) {      /* sceIoRead(fd, buf, size) */
    const uint32_t g = c->r[0], buf = c->r[1];
    int fd = hfd(g); if (fd < 0) { c->r[0] = sce_errno(EBADF); return; }
    if (trace_io()) fprintf(stderr, "[baca] fd=%d off=%lld len=%u\n", fd, (long long)lseek(fd, 0, SEEK_CUR), c->r[2]);
    ssize_t n = guest_read(fd, MEM + buf, c->r[2], -1); c->r[0] = n < 0 ? sce_errno(errno) : (uint32_t)n;
    if (n > 0 && overlay_of(g)) { off_t end = lseek(fd, 0, SEEK_CUR); if (end >= n) hle_cheat_patch(overlay_of(g), (uint64_t)(end - n), MEM + buf, (size_t)n); }
}
void hlen_sceIoPread(CPU *c) {     /* sceIoPread(fd, buf, size, SceOff offset) — offset 64-bit di stack [sp] (r3 dilewati, AAPCS) */
    const uint32_t g = c->r[0], buf = c->r[1];
    int fd = hfd(g); if (fd < 0) { c->r[0] = sce_errno(EBADF); return; }
    uint64_t off = (uint64_t)STACK_ARG(c, 0) | ((uint64_t)STACK_ARG(c, 1) << 32);
    if ((int64_t)off < 0) { c->r[0] = sce_errno(EINVAL); return; }
    if (trace_io()) fprintf(stderr, "[baca] fd=%d off=%lld len=%u\n", fd, (long long)off, c->r[2]);
    ssize_t n = guest_read(fd, MEM + buf, c->r[2], (long long)off); c->r[0] = n < 0 ? sce_errno(errno) : (uint32_t)n;
    if (n > 0 && overlay_of(g)) hle_cheat_patch(overlay_of(g), off, MEM + buf, (size_t)n);
}
void hlen_sceIoLseek(CPU *c) {     /* SceOff sceIoLseek(fd, SceOff off [r2:r3], whence [sp]) → r0:r1 */
    int fd = hfd(c->r[0]); if (fd < 0) { c->r[0] = sce_errno(EBADF); c->r[1] = 0xFFFFFFFFu; return; }
    int64_t off = (int64_t)((uint64_t)c->r[2] | ((uint64_t)c->r[3] << 32));
    off_t r = lseek(fd, (off_t)off, (int)STACK_ARG(c, 0));
    uint64_t v = r < 0 ? (uint64_t)(int64_t)(int32_t)sce_errno(errno) : (uint64_t)r;
    c->r[0] = (uint32_t)v; c->r[1] = (uint32_t)(v >> 32);
}
void hlen_sceIoLseek32(CPU *c) {   /* int sceIoLseek32(fd, int off, whence) */
    int fd = hfd(c->r[0]); if (fd < 0) { c->r[0] = sce_errno(EBADF); return; }
    off_t r = lseek(fd, (off_t)(int32_t)c->r[1], (int)c->r[2]); c->r[0] = r < 0 ? sce_errno(errno) : (uint32_t)r;
}
/* SceIoStat (psp2/io/stat.h): st_mode u32 @0, st_attr u32 @4, st_size SceOff @8, ctime/atime/mtime SceDateTime @16/32/48, st_private[6] */
void hlen_sceIoGetstat(CPU *c) {   /* sceIoGetstat(path, stat*) */
    char p[1024]; hle_map_path(GSTR(c->r[0]), p, sizeof p);
    struct stat st;
    if (stat(p, &st)) { c->r[0] = sce_errno(errno); return; }
    uint32_t s = c->r[1];
    memset(MEM + s, 0, 0x58);
    /* SCE_S_IFDIR 0x1000, SCE_S_IFREG 0x2000, izin baca/tulis user 0x0180 | 0x0006 (psp2/io/stat.h) */
    ST32(s, (S_ISDIR(st.st_mode) ? 0x1000u : 0x2000u) | 0x01FFu);
    ST32(s + 8, (uint32_t)st.st_size); ST32(s + 12, (uint32_t)((uint64_t)st.st_size >> 32));
    c->r[0] = 0;
}

/* ---- formatter printf guest (subset C: flag -+ #0, width, .prec, h hh l ll z, d i u x X o c s p f F e E g G %) */
int guest_vformat(char *out, size_t cap, const char *f, VaGuest *v) {
    size_t n = 0;
#define PUT(ch) do { if (n + 1 < cap) out[n] = (ch); n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        char spec[32]; int k = 0; spec[k++] = '%'; f++;
        while (strchr("-+ #0", *f) && k < 20) spec[k++] = *f++;
        if (*f == '*') { k += snprintf(spec + k, 12, "%d", (int32_t)va_u32(v)); f++; } else while (isdigit((unsigned char)*f) && k < 24) spec[k++] = *f++;
        if (*f == '.') { spec[k++] = *f++; if (*f == '*') { k += snprintf(spec + k, 12, "%d", (int32_t)va_u32(v)); f++; } else while (isdigit((unsigned char)*f) && k < 28) spec[k++] = *f++; }
        int lng = 0;
        while (strchr("hlzjt", *f)) { if (*f == 'l') lng++; if (*f == 'j') lng = 2; f++; }
        char conv = *f; char buf[512];
        if (conv == '%') { PUT('%'); continue; }
        spec[k] = 0;
        switch (conv) {
        case 'd': case 'i': {
            int64_t x = lng >= 2 ? (int64_t)va_u64(v) : (int64_t)(int32_t)va_u32(v);
            char s2[40]; snprintf(s2, sizeof s2, "%slld", spec); snprintf(buf, sizeof buf, s2, (long long)x); break; }
        case 'u': case 'x': case 'X': case 'o': {
            uint64_t x = lng >= 2 ? va_u64(v) : va_u32(v);
            char s2[40]; snprintf(s2, sizeof s2, "%sll%c", spec, conv); snprintf(buf, sizeof buf, s2, (unsigned long long)x); break; }
        case 'c': { char s2[40]; snprintf(s2, sizeof s2, "%sc", spec); snprintf(buf, sizeof buf, s2, (int)va_u32(v)); break; }
        case 's': { uint32_t p = va_u32(v); char s2[40]; snprintf(s2, sizeof s2, "%ss", spec); snprintf(buf, sizeof buf, s2, p ? GSTR(p) : "(null)"); break; }
        case 'p': snprintf(buf, sizeof buf, "0x%08x", va_u32(v)); break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
            uint64_t bits = va_u64(v); double d; memcpy(&d, &bits, 8);
            char s2[40]; snprintf(s2, sizeof s2, "%s%c", spec, conv); snprintf(buf, sizeof buf, s2, d); break; }
        default: snprintf(buf, sizeof buf, "<%%%c?>", conv); break;
        }
        for (char *q = buf; *q; q++) PUT(*q);
    }
    if (cap) out[n < cap ? n : cap - 1] = 0;
    return (int)n;
#undef PUT
}
void hlen_sceClibPrintf(CPU *c) { VaGuest v; va_init(&v, c, 1); char b[4096]; int n = guest_vformat(b, sizeof b, GSTR(c->r[0]), &v); fputs("[guest] ", stderr); fputs(b, stderr); c->r[0] = (uint32_t)n; }
void hlen_printf(CPU *c) { hlen_sceClibPrintf(c); }
void hlen_sceClibMemset(CPU *c) { memset(MEM + c->r[0], (int)c->r[1], c->r[2]); }
void hlen_snprintf(CPU *c) {       /* snprintf(buf, n, fmt, ...) */
    VaGuest v; va_init(&v, c, 3); char b[8192];
    int n = guest_vformat(b, sizeof b, GSTR(c->r[2]), &v);
    if (c->r[1]) { size_t m = c->r[1] - 1 < (uint32_t)n ? c->r[1] - 1 : (size_t)n; memcpy(MEM + c->r[0], b, m); MEM[c->r[0] + m] = 0; }
    c->r[0] = (uint32_t)n;
}
void hlen_sprintf(CPU *c) {        /* sprintf(buf, fmt, ...) */
    VaGuest v; va_init(&v, c, 2); char b[8192];
    int n = guest_vformat(b, sizeof b, GSTR(c->r[1]), &v);
    memcpy(MEM + c->r[0], b, (size_t)n + 1); c->r[0] = (uint32_t)n;
}
