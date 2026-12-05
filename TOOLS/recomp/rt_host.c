/* rt_host.c — runtime uji di host Linux: memuat image guest, dispatch tak langsung, laporan UNIMPL/HLE. */
#include "recomp_funcs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SWITCH__
#include <malloc.h>
#include <string.h>
#include "hle/guest_heap.h"
#else
#include <sys/mman.h>
#include <execinfo.h>
#endif

uint8_t *MEM;

/* Tembolok target panggilan tak langsung. recomp_table berisi puluhan ribu fungsi: pencarian biner tiap
   panggilan virtual memakan ~12% sampel FrameStepLoop di profil. Isinya hanya indeks tabel dan selalu
   dicocokkan lagi dengan alamatnya, jadi aman dipakai bersama antar-thread tanpa kunci: isi yang basi atau
   direbut target lain hanya membuat pencarian biner diulang, tidak bisa salah memanggil fungsi. */
#define ICALL_BITS 14
static uint32_t icall_cache[1u << ICALL_BITS];

void call_indirect(CPU *c, uint32_t target) {
    uint32_t a = target & ~1u;
    uint32_t *slot = &icall_cache[((a >> 1) ^ (a >> (1 + ICALL_BITS))) & ((1u << ICALL_BITS) - 1)];
    unsigned hit = __atomic_load_n(slot, __ATOMIC_RELAXED);
    if (__builtin_expect(hit < recomp_table_count && recomp_table[hit].addr == a, 1)) { recomp_table[hit].fn(c); return; }
    unsigned lo = 0, hi = recomp_table_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (recomp_table[mid].addr < a) lo = mid + 1; else hi = mid;
    }
    if (lo < recomp_table_count && recomp_table[lo].addr == a) {
        __atomic_store_n(slot, lo, __ATOMIC_RELAXED);
        recomp_table[lo].fn(c);
        return;
    }
    fprintf(stderr, "call_indirect: target 0x%08X bukan awal fungsi\n", target);
    fprintf(stderr, "  r0=%08X r1=%08X r2=%08X r3=%08X sp=%08X lr=%08X\n", c->r[0], c->r[1], c->r[2], c->r[3], c->r[13], c->r[14]);
#ifdef __SWITCH__
    { void switch_log_backtrace(void); switch_log_backtrace(); }
#else
    fputs("  jejak panggilan host (f_XXXXXXXX = fungsi guest):\n", stderr);
    void *bt[64]; int n = backtrace(bt, 64); fflush(stderr); backtrace_symbols_fd(bt, n, 2);
#endif
    abort();
}
void recomp_unimpl(CPU *c, uint32_t addr) { (void)c; fprintf(stderr, "UNIMPL @0x%08X\n", addr); abort(); }
void recomp_trap(CPU *c, uint32_t addr) { (void)c; fprintf(stderr, "TRAP (bkpt/udf) @0x%08X\n", addr); abort(); }
void recomp_noreturn(CPU *c, uint32_t addr) { (void)c; fprintf(stderr, "NORETURN setelah 0x%08X\n", addr); exit(3); }
void hle_missing(CPU *c, const char *lib, const char *name, uint32_t nid) {
    /* tahap porting: catat tiap fungsi sekali, kembalikan 0, dan lanjut */
    static uint32_t seen[256]; static unsigned ns;
    c->r[0] = 0;
    for (unsigned i = 0; i < ns && i < 256; i++) if (seen[i] == nid) return;
    if (ns < 256) seen[ns++] = nid;
    fprintf(stderr, "HLE belum ada: %s %s (0x%08X)\n", lib, name, nid);
}

/* memuat ELF modul Vita (dump terdekripsi: PT_LOAD pada vaddr asli) atau linked.elf (section) ke MEM.
   expect_vaddr: vaddr segmen pertama yang dipakai saat rekompilasi (0 = tidak dicek). */
int rt_load_image_checked(const char *path, uint32_t expect_vaddr) {
    if (!MEM) {
#ifdef __SWITCH__
        /* tanpa reservasi 4 GB: alamat guest di luar jendela ini (termasuk NULL) membuat proses crash */
        const size_t size = GUEST_STACK_END - GUEST_WINDOW_BASE;
        uint8_t *block = memalign(0x1000, size);
        if (!block) { fprintf(stderr, "memori guest %zu MB gagal dialokasi (jalankan lewat title takeover)\n", size >> 20); return -1; }
        memset(block, 0, size);
        MEM = (uint8_t *)((uintptr_t)block - GUEST_WINDOW_BASE);
#else
        MEM = mmap(NULL, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (MEM == MAP_FAILED) { MEM = NULL; return -1; }
#endif
    }
    FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "tidak bisa membuka %s\n", path); return -1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n); if (fread(b, 1, n, f) != (size_t)n) { fclose(f); free(b); return -1; } fclose(f);
    if (memcmp(b, "\x7f" "ELF", 4)) { fprintf(stderr, "%s bukan ELF (masih terenkripsi?)\n", path); free(b); return -1; }
    uint32_t phoff, shoff; uint16_t phnum, shnum;
    memcpy(&phoff, b + 28, 4); memcpy(&shoff, b + 32, 4); memcpy(&phnum, b + 44, 2); memcpy(&shnum, b + 48, 2);
    int first = 1;
    if (phnum) {
        for (int i = 0; i < phnum; i++) {
            uint32_t p[8]; memcpy(p, b + phoff + 32 * i, 32);
            if (p[0] != 1) continue;                       /* PT_LOAD */
            if (first && expect_vaddr && p[2] != expect_vaddr) {
                fprintf(stderr, "%s: vaddr segmen 0x%08X, diharapkan 0x%08X (file modul lain?)\n", path, p[2], expect_vaddr);
                free(b); return -1;
            }
            first = 0;
            memcpy(MEM + p[2], b + p[1], p[4]);
            memset(MEM + p[2] + p[4], 0, p[5] - p[4]);
        }
    } else {
        for (int i = 0; i < shnum; i++) {
            uint32_t s[10]; memcpy(s, b + shoff + 40 * i, 40);
            if (s[1] == 1) memcpy(MEM + s[3], b + s[4], s[5]);
        }
    }
    free(b);
    return 0;
}
int rt_load_image(const char *path) { return rt_load_image_checked(path, 0); }
