/* hle_stdio.c — stdio SceLibc di atas FILE host. FILE* guest = blok kecil di heap guest (buram bagi game).
   _Stderr (variabel import) dipetakan ke stderr host. */
#include "recomp_funcs.h"
#include "recomp_vars.h"
#include "hle_util.h"
#include "guest_heap.h"
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <pthread.h>
#include "guest_io.h"
static int trace_io(void) { static int t = -1; if (__builtin_expect(t < 0, 0)) t = getenv("SENRAN_TRACE_IO") != NULL; return t; }   /* getenv sekali saja */

#define A0 c->r[0]
#define MAX_FILES 128
static struct { uint32_t guest; FILE *f; uint8_t *ov; } files[MAX_FILES];   /* ov = isi save yang dicurangi (hanya di memori) */
static pthread_mutex_t files_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *host_file(uint32_t g) {
#ifdef VAR_SceLibc_DDF9BB09
    if (g == VAR_SceLibc_DDF9BB09) return stderr;
#endif
    FILE *r = NULL; pthread_mutex_lock(&files_lock);
    for (int i = 0; i < MAX_FILES; i++) if (files[i].f && files[i].guest == g) { r = files[i].f; break; }
    pthread_mutex_unlock(&files_lock); return r;
}
uint8_t *hle_cheat_overlay(const char *path);   /* hle_cheat.c */
void hle_cheat_patch(const uint8_t *overlay, uint64_t off, uint8_t *dst, size_t n);
void hlen_fopen(CPU *c) {
    char p[1024]; hle_map_path(GSTR(c->r[0]), p, sizeof p);
    uint8_t *ov = (!strcmp(GSTR(c->r[1]), "r") || !strcmp(GSTR(c->r[1]), "rb")) ? hle_cheat_overlay(p) : NULL;
    FILE *f = fopen(p, GSTR(c->r[1]));
    if (trace_io()) fprintf(stderr, "[io] fopen %s (%s) -> %s\n", GSTR(c->r[0]), GSTR(c->r[1]), f ? "ok" : "gagal");
    if (!f) { free(ov); fprintf(stderr, "[io] gagal fopen %s\n", GSTR(c->r[0])); A0 = 0; return; }
    uint32_t g = gheap_malloc(&g_heap, 16);
    pthread_mutex_lock(&files_lock);
    for (int i = 0; g && i < MAX_FILES; i++) if (!files[i].f) { files[i].guest = g; files[i].f = f; files[i].ov = ov; pthread_mutex_unlock(&files_lock); memset(MEM + g, 0, 16); A0 = g; return; }
    pthread_mutex_unlock(&files_lock);
    fclose(f); free(ov); if (g) gheap_free(&g_heap, g); A0 = 0;
}
void hlen_fclose(CPU *c) {
    uint32_t g = A0; FILE *f = NULL;
    pthread_mutex_lock(&files_lock);
    for (int i = 0; i < MAX_FILES; i++) if (files[i].f && files[i].guest == g) { f = files[i].f; free(files[i].ov); files[i].ov = NULL; files[i].f = NULL; break; }
    pthread_mutex_unlock(&files_lock);
    if (!f) { A0 = 0xFFFFFFFFu; return; }
    gheap_free(&g_heap, g); A0 = fclose(f) ? 0xFFFFFFFFu : 0;
}
void hlen_fread(CPU *c) {
    FILE *f = host_file(c->r[3]); const uint32_t size = c->r[1], count = c->r[2], dst = c->r[0];
    uint8_t *ov = NULL; long pos = 0;
    if (f) { pthread_mutex_lock(&files_lock); for (int i = 0; i < MAX_FILES; i++) if (files[i].f == f) ov = files[i].ov; pthread_mutex_unlock(&files_lock); if (ov) pos = ftell(f); }
    size_t got = (f && size) ? guest_fread_bytes(MEM + dst, (size_t)size * count, f) : 0;
    if (ov && got && pos >= 0) hle_cheat_patch(ov, (uint64_t)pos, MEM + dst, got);
    A0 = size ? (uint32_t)(got / size) : 0;
}
void hlen_fseek(CPU *c) { FILE *f = host_file(c->r[0]); A0 = (f && !fseek(f, (long)(int32_t)c->r[1], (int)c->r[2])) ? 0 : 0xFFFFFFFFu; }
void hlen_ftell(CPU *c) { FILE *f = host_file(A0); A0 = f ? (uint32_t)ftell(f) : 0xFFFFFFFFu; }

/* va_list ARM = satu pointer ke argumen di memori */
static void va_from_list(VaGuest *v, CPU *c, uint32_t ap) { v->c = c; v->reg = 4; v->sp = ap; }
static int to_stream(uint32_t stream, const char *fmt, VaGuest *v) {
    char b[8192]; int n = guest_vformat(b, sizeof b, fmt, v);
    FILE *f = host_file(stream); if (!f) return -1;
    fputs(b, f); return n;
}
void hlen_fprintf(CPU *c) { VaGuest v; va_init(&v, c, 2); A0 = (uint32_t)to_stream(c->r[0], GSTR(c->r[1]), &v); }
void hlen_vfprintf(CPU *c) { VaGuest v; va_from_list(&v, c, c->r[2]); A0 = (uint32_t)to_stream(c->r[0], GSTR(c->r[1]), &v); }
void hlen_vsnprintf(CPU *c) {                    /* (buf, n, fmt, va_list) */
    VaGuest v; va_from_list(&v, c, c->r[3]); char b[8192];
    int n = guest_vformat(b, sizeof b, GSTR(c->r[2]), &v);
    if (c->r[1]) { size_t m = strlen(b); if (m > c->r[1] - 1) m = c->r[1] - 1; memcpy(MEM + c->r[0], b, m); MEM[c->r[0] + m] = 0; }
    A0 = (uint32_t)n;
}
void hlen_sceClibSnprintf(CPU *c) { hlen_snprintf(c); }
void hlen_sceClibVsnprintf(CPU *c) { hlen_vsnprintf(c); }
void hlen_sceClibVprintf(CPU *c) {               /* (fmt, va_list) */
    VaGuest v; va_from_list(&v, c, c->r[1]); char b[4096];
    int n = guest_vformat(b, sizeof b, GSTR(c->r[0]), &v);
    fputs("[guest] ", stderr); fputs(b, stderr); A0 = (uint32_t)n;
}
void hlen_sceClibStrnlen(CPU *c) { A0 = (uint32_t)strnlen(GSTR(c->r[0]), c->r[1]); }

/* sscanf: tiap konversi diteruskan satu per satu ke sscanf host */
void hlen_sscanf(CPU *c) {
    const char *s = GSTR(c->r[0]), *f = GSTR(c->r[1]), *begin = s;
    VaGuest v; va_init(&v, c, 2); int count = 0, converted = 0;
    while (*f) {
        if (isspace((unsigned char)*f)) { while (isspace((unsigned char)*s)) s++; f++; continue; }
        if (*f != '%' || f[1] == '%') { if (*f == '%') { f++; while (isspace((unsigned char)*s)) s++; } if (*s != *f) break; s++; f++; continue; }
        f++;
        int skip = 0; if (*f == '*') { skip = 1; f++; }
        char width[12]; int w = 0; while (isdigit((unsigned char)*f) && w < 10) width[w++] = *f++;
        width[w] = 0;
        int h = 0, l = 0; while (*f && strchr("hljzt", *f)) { if (*f == 'h') h++; if (*f == 'l') l++; if (*f == 'j') l = 2; f++; }
        char conv = *f; if (!conv) break;
        f++;
        if (conv == 'n') { if (!skip) ST32(va_u32(&v), (uint32_t)(s - begin)); continue; }
        char spec[80]; int used = 0;
        if (conv == '[') {
            const char *e = f; if (*e == '^') e++; if (*e == ']') e++; while (*e && *e != ']') e++;
            if (!*e || e - f > 50) break;
            snprintf(spec, sizeof spec, "%%%s[%.*s]%%n", width, (int)(e - f), f); f = e + 1;
        } else if (strchr("diuoxX", conv)) snprintf(spec, sizeof spec, "%%%sll%c%%n", width, conv);
        else if (strchr("aefgAEFG", conv)) snprintf(spec, sizeof spec, "%%%sl%c%%n", width, conv);
        else if (conv == 's' || conv == 'c') snprintf(spec, sizeof spec, "%%%s%c%%n", width, conv);
        else break;
        union { long long i; double d; char str[4096]; } t; memset(&t, 0, sizeof t);
        if ((conv == 'c' || conv == 's' || conv == '[') && strlen(s) >= sizeof t.str) break;
        if (conv == 'c' && w && atoi(width) >= (int)sizeof t.str) break;
        int r = sscanf(s, spec, (void *)&t, &used);
        if (r != 1) { if (r == EOF && !converted) { A0 = 0xFFFFFFFFu; return; } break; }
        converted++;
        if (!skip) {
            uint32_t p = va_u32(&v);
            if (strchr("diuoxX", conv)) { if (l >= 2) { uint64_t u = (uint64_t)t.i; memcpy(MEM + p, &u, 8); } else if (h >= 2) ST8(p, (uint32_t)t.i); else if (h) ST16(p, (uint32_t)t.i); else ST32(p, (uint32_t)t.i); }
            else if (strchr("aefgAEFG", conv)) { if (l) memcpy(MEM + p, &t.d, 8); else { float x = (float)t.d; memcpy(MEM + p, &x, 4); } }
            else if (conv == 'c') memcpy(MEM + p, t.str, w ? (size_t)atoi(width) : 1);
            else strcpy((char *)MEM + p, t.str);
            count++;
        }
        s += used;
    }
    A0 = (uint32_t)count;
}
