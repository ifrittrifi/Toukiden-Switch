/* hle_crt.c — SceLibc/SceLibstdcxx: startup CRT, atexit, guard statis, heap, mspace, operator new/delete.
   Alur startup terverifikasi dari fn_811D07DC (module_start): __cxa_set_dso_handle_main → (TLS bila param≠0)
   → argv → init_array 0x814256D4–0x81425C64 → main fn_8113B4A8(argc, argv) → exit. */
#include "recomp_funcs.h"
#include "recomp_vars.h"
#include "guest_heap.h"
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
static int trace_heap(void) { static int t = -1; if (__builtin_expect(t < 0, 0)) t = getenv("SENRAN_TRACE_HEAP") != NULL; return t; }   /* getenv sekali saja */

GHeap g_heap;
#define A0 c->r[0]
#define A1 c->r[1]
#define A2 c->r[2]

void hle_init_vars(void) {
    gheap_init(&g_heap, GUEST_HEAP_BASE, GUEST_HEAP_SIZE);
    /* _Touptab/_Tolotab (Dinkumware): variabel = pointer ke tabel short, indeks -1 (EOF) .. 255, locale "C".
       Pola pemakaian terverifikasi: fn_812DF294 → ldr r0,[var]; ldrsh r0,[r0, r1, lsl #1]. */
#ifdef VAR_SceLibc_D662E07C
    uint32_t tu = VAR_SceLibc_36878958 + 0x10, tl = VAR_SceLibc_D662E07C + 0x10;
    for (int i = -1; i < 256; i++) {
        int up = i < 0 ? -1 : toupper(i), lo = i < 0 ? -1 : tolower(i);
        ST16(tu + 2 * (i + 1), (uint16_t)up); ST16(tl + 2 * (i + 1), (uint16_t)lo);
    }
    ST32(VAR_SceLibc_36878958, tu + 2);
    ST32(VAR_SceLibc_D662E07C, tl + 2);
#endif
#ifdef VAR_SceLibKernel_93B8AA67
    ST32(VAR_SceLibKernel_93B8AA67, 0x5EC0A11Eu);
#endif
    /* ScePerf _pLibPerfCaptureFlagPtr: pointer ke flag capture profiler = 0 (tidak ada Razor) */
#ifdef VAR_ScePerf_936A5F31
    ST32(VAR_ScePerf_936A5F31, VAR_ScePerf_936A5F31 + 0x10); ST32(VAR_ScePerf_936A5F31 + 0x10, 0);   /* __stack_chk_guard: nilai bebas, hanya dibandingkan */
#endif
}

/* ---- CRT */
void hlen___cxa_set_dso_handle_main(CPU *c) { (void)c; }                                  /* __cxa_set_dso_handle_main */
void hlen__sceLdTlsRegisterModuleInfo(CPU *c) { A0 = 0; }                                   /* _sceLdTlsRegisterModuleInfo (tidak dipanggil: param TLS = 0) */
#define MAX_ATEXIT 1024
static struct { uint32_t fn, arg, dso; } atex[MAX_ATEXIT]; static int n_atex;
static void reg_atexit(CPU *c, uint32_t f, uint32_t a, uint32_t d) {
    if (n_atex < MAX_ATEXIT) { atex[n_atex].fn = f; atex[n_atex].arg = a; atex[n_atex].dso = d; n_atex++; }
    A0 = 0;
}
void hlen___cxa_atexit(CPU *c) { reg_atexit(c, A0, A1, A2); }                /* __cxa_atexit(fn, arg, dso) */
void hlen___aeabi_atexit(CPU *c) { reg_atexit(c, A1, A0, A2); }                /* __aeabi_atexit(arg, fn, dso) */
/* guard statis ABI ARM: bit0 kata guard = sudah diinisialisasi */
void hlen___cxa_guard_acquire(CPU *c) { A0 = (LD32(A0) & 1) ? 0 : 1; }               /* __cxa_guard_acquire */
void hlen___cxa_guard_release(CPU *c) { ST32(A0, 1); }                              /* __cxa_guard_release */
void hlen_exit(CPU *c) { fprintf(stderr, "[guest] exit(%d)\n", (int32_t)A0); exit((int)A0); }  /* exit */
void hlen_abort(CPU *c) { (void)c; fprintf(stderr, "[guest] abort()\n"); abort(); }            /* abort */

/* ---- heap */
void hlen_malloc(CPU *c) { A0 = gheap_malloc(&g_heap, A0); }           /* malloc */
void hlen_free(CPU *c) { gheap_free(&g_heap, A0); }                  /* free */
void hlen_memalign(CPU *c) { A0 = gheap_memalign(&g_heap, A0, A1); }     /* memalign(align, size) */
void hlen__Znwj(CPU *c) { A0 = gheap_malloc(&g_heap, A0 ? A0 : 1); } /* operator new(unsigned) */
void hlen__Znaj(CPU *c) { A0 = gheap_malloc(&g_heap, A0 ? A0 : 1); } /* operator new[](unsigned) */
void hlen__ZdlPv(CPU *c) { gheap_free(&g_heap, A0); }                  /* operator delete(void*) */
void hlen__ZdaPv(CPU *c) { gheap_free(&g_heap, A0); }                  /* operator delete[](void*) */

/* ---- mspace: mspace_create(base, capacity) — 2 argumen, terverifikasi dari pemanggil @0x81223E6C..0x81223E72.
   Handle = alamat base. Metadata allocator di sisi host. */
#define MAX_MSP 64
static struct { uint32_t base; GHeap h; int used; } msp[MAX_MSP];
static GHeap *msp_get(uint32_t hnd) {
    for (int i = 0; i < MAX_MSP; i++) if (msp[i].used && msp[i].base == hnd) return &msp[i].h;
    fprintf(stderr, "mspace tidak dikenal 0x%08X\n", hnd); abort();
}
void hlen_mspace_create(CPU *c) {                                               /* mspace_create */
    for (int i = 0; i < MAX_MSP; i++) if (!msp[i].used) {
        msp[i].used = 1; msp[i].base = A0; gheap_init(&msp[i].h, A0 + 64, A1 - 64);
        if (trace_heap()) fprintf(stderr, "[heap] mspace_create(0x%08X, 0x%X) lr=%08X\n", A0, A1, c->r[14]);
        return; }
    A0 = 0;
}
void hlen_mspace_destroy(CPU *c) {                                               /* mspace_destroy */
    for (int i = 0; i < MAX_MSP; i++) if (msp[i].used && msp[i].base == A0) msp[i].used = 0;
    A0 = 0;
}
void hlen_mspace_malloc(CPU *c) {
    uint32_t m = A0, sz = A1;
    A0 = gheap_malloc(msp_get(m), sz);
    if (trace_heap()) fprintf(stderr, "[heap] mspace_malloc(0x%08X, 0x%X) -> 0x%08X lr=%08X\n", m, sz, A0, c->r[14]);
}               /* mspace_malloc(msp, size) */
void hlen_mspace_free(CPU *c) { gheap_free(msp_get(A0), A1); }                     /* mspace_free(msp, p) */
/* mspace_memalign: urutan argumen size/align BELUM terverifikasi (wrapper fn_81223F48 menjepit r2 >= 16,
   bisa alignment ala dlmalloc atau ukuran minimum) → sengaja belum diimplementasi. */

/* ---- inisialisasi statis iostream: objek cout/cerr ada di modul libstdc++ Vita; belum diemulasikan */
void hlen__ZNSt8ios_base4InitC1Ev(CPU *c) { (void)c; }  /* std::ios_base::Init::Init() */
void hlen__ZNSt8ios_base4InitD1Ev(CPU *c) { (void)c; }  /* std::ios_base::Init::~Init() */
void hlen__ZNSt6_WinitC1Ev(CPU *c) { (void)c; }  /* std::_Winit::_Winit() */
void hlen__ZNSt6_WinitD1Ev(CPU *c) { (void)c; }  /* std::_Winit::~_Winit() */
