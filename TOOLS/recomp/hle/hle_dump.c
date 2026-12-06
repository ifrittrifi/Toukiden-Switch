/* hle_dump.c — dump memori game untuk riset gauge (diagnostik, config.ini cheat_dump=true).
   Pemicu: plus + L3 (tekan sekali). Layar berhenti sementara selama dump ditulis.
   Hasil: sdmc:/switch/Toukiden2-Switch/cache/cheat/NN/memori.bin.gz + info.txt
   Format SKMEM1: "SKMEM1\n" lalu rekaman {u32 alamat, u32 panjang, byte...} (gzip), alamat guest asli.
   Isi dump = turunan data game: simpan privat, jangan unggah ke repo publik. */
#include "recomp_funcs.h"
#include "guest_heap.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <zlib.h>

#define DUMP_ROOT "sdmc:/switch/Toukiden2-Switch/cache/cheat"
#define IMAGE_AT 0x818F4000u
#define IMAGE_LEN 0x324030u
#define COMBO 0x000Au   /* start (plus) + L3 */

typedef struct { gzFile gz; unsigned blocks; unsigned long long bytes; int err; } Out;

static void put(Out *o, uint32_t addr, uint32_t len) {
    uint32_t hdr[2] = { addr, len };
    if (gzwrite(o->gz, hdr, 8) != 8 || gzwrite(o->gz, MEM + addr, len) != (int)len) o->err = 1;
    o->blocks++; o->bytes += len;
}
static void cb(uint32_t user, uint32_t size, void *arg) {
    Out *o = arg;
    if (!o->err && size) put(o, user, size);
}

static void dump_now(void) {
    static unsigned seq;
    char dir[160], path[200];
    mkdir("sdmc:/switch", 0777); mkdir("sdmc:/switch/Toukiden2-Switch", 0777);
    mkdir("sdmc:/switch/Toukiden2-Switch/cache", 0777); mkdir(DUMP_ROOT, 0777);
    for (;; seq++) {   /* nomor berikutnya yang belum ada */
        snprintf(dir, sizeof dir, DUMP_ROOT "/%02u", seq);
        if (mkdir(dir, 0777) == 0) break;
        if (seq > 98) { fprintf(stderr, "[dump] folder penuh (00-99)\n"); return; }
    }
    snprintf(path, sizeof path, "%s/memori.bin.gz", dir);
    Out o = { gzopen(path, "wb1"), 0, 0, 0 };
    if (!o.gz) { fprintf(stderr, "[dump] gagal membuka %s\n", path); return; }
    fprintf(stderr, "[dump] mulai -> %s\n", path);
    time_t t0 = time(NULL);
    gzwrite(o.gz, "SKMEM1\n", 7);
    put(&o, IMAGE_AT, IMAGE_LEN);
    gheap_each_used(&g_heap, cb, &o);
    gzclose(o.gz);
    snprintf(path, sizeof path, "%s/info.txt", dir);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "blok=%u\nbyte=%llu\ndurasi=%lds\nstatus=%s\n", o.blocks, o.bytes, (long)(time(NULL) - t0), o.err ? "GAGAL tulis" : "ok");
        fclose(f);
    }
    fprintf(stderr, "[dump] %s: %u blok, %llu byte, %lds\n", o.err ? "GAGAL" : "selesai", o.blocks, o.bytes, (long)(time(NULL) - t0));
    seq++;
}

void hle_dump_poll(uint32_t buttons) {
    static int was;
    int down = (buttons & COMBO) == COMBO;
    if (down && !was) dump_now();
    was = down;
}
