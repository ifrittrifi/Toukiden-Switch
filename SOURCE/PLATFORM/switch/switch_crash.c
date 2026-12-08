/* switch_crash.c — saat crash, tulis register, alamat guest yang diakses, dan jejak panggilan ke Toukiden2-Switch.log.
   Nama fungsi diambil dari romfs:/symbols.txt (keluaran `nm -n` ELF yang sama, dibuat saat build). */
#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

alignas(16) u8 __nx_exception_stack[0x10000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
u32 __nx_exception_ignoredebug = 1;

extern uint8_t *MEM;
void switch_setup(void);   /* jangkar untuk menghitung selisih alamat jalan vs alamat ELF */

static int readable(u64 a, u64 n) {
    MemoryInfo mi; u32 page;
    if (R_FAILED(svcQueryMemory(&mi, &page, a))) return 0;
    return (mi.perm & Perm_R) && a + n <= mi.addr + mi.size;
}

static void symbolize(const u64 *addr, int n) {
    FILE *f = fopen("romfs:/symbols.txt", "r");
    if (!f) { fprintf(stderr, "[crash] symbols.txt tidak ada\n"); return; }
    static char line[512], best[32][160]; static u64 at[32], target[32];
    u64 anchor = 0;
    while (fgets(line, sizeof line, f)) {
        char *end; u64 v = strtoull(line, &end, 16);
        if (end != line && strlen(end) > 3 && !strncmp(end + 3, "switch_setup\n", 13)) { anchor = v; break; }
    }
    if (!anchor) { fclose(f); fprintf(stderr, "[crash] jangkar simbol tidak ditemukan\n"); return; }
    const u64 slide = (u64)(uintptr_t)&switch_setup - anchor;
    for (int i = 0; i < n; i++) { target[i] = addr[i] - slide; at[i] = 0; best[i][0] = 0; }
    rewind(f);
    while (fgets(line, sizeof line, f)) {
        char *end; u64 v = strtoull(line, &end, 16);
        if (end == line || strlen(end) < 4) continue;
        for (int i = 0; i < n; i++)
            if (v <= target[i] && v >= at[i]) { at[i] = v; snprintf(best[i], sizeof best[i], "%.*s", (int)strcspn(end + 3, "\n"), end + 3); }
    }
    fclose(f);
    for (int i = 0; i < n; i++)
        fprintf(stderr, "[crash]  #%d elf=0x%llx %s+0x%llx\n", i, (unsigned long long)target[i], best[i][0] ? best[i] : "?", (unsigned long long)(target[i] - at[i]));
}

/* jejak panggilan thread saat ini (dipakai pencatat error OpenGL) */
void switch_log_backtrace(void) {
    static Mutex lock;
    mutexLock(&lock);
    u64 bt[20]; int n = 0;
    for (u64 fp = (u64)(uintptr_t)__builtin_frame_address(0); n < 20 && fp && !(fp & 15) && readable(fp, 16);) {
        const u64 next = ((const u64 *)fp)[0], ret = ((const u64 *)fp)[1];
        if (!ret) break;
        bt[n++] = ret;
        if (next <= fp) break;
        fp = next;
    }
    symbolize(bt, n);
    mutexUnlock(&lock);
}

void __libnx_exception_handler(ThreadExceptionDump *d) {
    fprintf(stderr, "\n[crash] jenis=0x%x esr=0x%x pc=0x%llx lr=0x%llx sp=0x%llx far=0x%llx\n", d->error_desc, d->esr,
        (unsigned long long)d->pc.x, (unsigned long long)d->lr.x, (unsigned long long)d->sp.x, (unsigned long long)d->far.x);
    if (MEM) {
        const u64 g = d->far.x - (u64)(uintptr_t)MEM;
        if (g < (1ull << 32)) fprintf(stderr, "[crash] alamat guest yang diakses: 0x%08llx\n", (unsigned long long)g);
    }
    MemoryInfo mi; u32 page;   /* izin halaman yang diakses: membedakan kunci IPC/perangkat/pemetaan stack */
    if (R_SUCCEEDED(svcQueryMemory(&mi, &page, d->far.x)))
        fprintf(stderr, "[crash] halaman: blok 0x%llx ukuran 0x%llx tipe 0x%x atribut 0x%x izin 0x%x ipc %u device %u\n",
            (unsigned long long)mi.addr, (unsigned long long)mi.size, mi.type, mi.attr, mi.perm,
            (unsigned)mi.ipc_refcount, (unsigned)mi.device_refcount);
    for (int i = 0; i < 29; i += 4)
        fprintf(stderr, "[crash] x%-2d %016llx %016llx %016llx %016llx\n", i, (unsigned long long)d->cpu_gprs[i].x,
            (unsigned long long)(i + 1 < 29 ? d->cpu_gprs[i + 1].x : 0), (unsigned long long)(i + 2 < 29 ? d->cpu_gprs[i + 2].x : 0),
            (unsigned long long)(i + 3 < 29 ? d->cpu_gprs[i + 3].x : 0));
    u64 bt[32]; int n = 0;
    bt[n++] = d->pc.x; bt[n++] = d->lr.x;
    for (u64 fp = d->fp.x; n < 32 && fp && !(fp & 15) && readable(fp, 16);) {
        const u64 next = ((const u64 *)fp)[0], ret = ((const u64 *)fp)[1];
        if (!ret) break;
        bt[n++] = ret;
        if (next <= fp) break;
        fp = next;
    }
    symbolize(bt, n);
    fflush(NULL);
}
