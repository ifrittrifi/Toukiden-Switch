/* recomp_cpu.h — state CPU guest + basis memori (dipakai kode C hasil rekompilasi dan HLE C++). */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct CPU {
    uint32_t r[16];
    uint32_t s[64];            /* s0..s63 = d0..d31 = q0..q15 (bank VFP/NEON) */
    uint8_t N, Z, C, V;        /* APSR */
    uint8_t fN, fZ, fC, fV;    /* FPSCR NZCV */
    uint32_t fpscr;
    uint32_t ret_pc;
    uint32_t excl_addr;        /* monitor eksklusif ldrex/strex */
    uint32_t excl_val;         /* nilai saat ldrex: strex = compare-and-swap atomik di host */
    uint32_t excl_val_hi;      /* bagian atas untuk ldrexd/strexd */
    int excl_valid;
} CPU;

typedef void (*RecompFn)(CPU *c);
typedef struct { uint32_t addr; RecompFn fn; } RecompEntry;
extern const RecompEntry recomp_table[];
extern const unsigned recomp_table_count;

/* Basis ruang alamat guest 4 GB. Diisi sekali (rt_host.c) sebelum kode guest jalan. Untuk berkas hasil
   rekompilasi (RECOMP_CODE) dinyatakan const: tanpa itu kompiler memuat ulang MEM sesudah setiap tulis
   memori guest. */
#ifdef RECOMP_CODE
extern uint8_t *const MEM;
#else
extern uint8_t *MEM;
#endif
void call_indirect(CPU *c, uint32_t target);
/* panggil fungsi guest dari HLE: argumen r0..r3, memakai stack di bawah SP thread pemanggil (atau stack baru bila sp=0) */
uint32_t rt_call_guest(uint32_t fn, const uint32_t *args, int nargs, uint32_t sp);
CPU *rt_current_cpu(void);
#ifdef __cplusplus
}
#endif
