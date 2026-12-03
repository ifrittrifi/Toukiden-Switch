/* recomp_rt.h — runtime minimal untuk kode hasil armrecomp.py (guest ARMv7 32-bit, little-endian). */
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <float.h>
#include <setjmp.h>

#include "recomp_cpu.h"
/* fiber: slot jmp_buf untuk buffer konteks guest di c->r[0] (lihat hle_fiber.c) */
jmp_buf *fiber_save_slot(CPU *c);

void recomp_unimpl(CPU *c, uint32_t addr);

#define UNIMPL(a) recomp_unimpl(c, (a))
#define RETURN() return
void recomp_noreturn(CPU *c, uint32_t addr);
void recomp_trap(CPU *c, uint32_t addr);
#define TRAP(a) recomp_trap(c, (a))
#define NORETURN(a) do { recomp_noreturn(c, (a)); return; } while (0)

static inline uint32_t LD32(uint32_t a) { uint32_t v; memcpy(&v, MEM + a, 4); return v; }
static inline uint32_t LD16(uint32_t a) { uint16_t v; memcpy(&v, MEM + a, 2); return v; }
static inline uint32_t LD8(uint32_t a)  { return MEM[a]; }
static inline void ST32(uint32_t a, uint32_t v) { memcpy(MEM + a, &v, 4); }
static inline void ST16(uint32_t a, uint32_t v) { uint16_t h = (uint16_t)v; memcpy(MEM + a, &h, 2); }
static inline void ST8(uint32_t a, uint32_t v)  { MEM[a] = (uint8_t)v; }

static inline uint32_t ROR(uint32_t x, unsigned n) { n &= 31; return n ? (x >> n) | (x << (32 - n)) : x; }
static inline uint32_t LSLR(uint32_t x, uint32_t s) { s &= 0xFF; return s >= 32 ? 0 : x << s; }
static inline uint32_t LSRR(uint32_t x, uint32_t s) { s &= 0xFF; return s >= 32 ? 0 : x >> s; }
static inline uint32_t ASRR(uint32_t x, uint32_t s) { s &= 0xFF; return (uint32_t)((int32_t)x >> (s >= 32 ? 31 : s)); }
static inline uint32_t RORR(uint32_t x, uint32_t s) { return ROR(x, s & 31); }
static inline uint8_t LSLRC(CPU *c, uint32_t x, uint32_t s) { s &= 0xFF; if (!s) return c->C; if (s > 32) return 0; return (uint8_t)((x >> (32 - s)) & 1); }
static inline uint8_t LSRRC(CPU *c, uint32_t x, uint32_t s) { s &= 0xFF; if (!s) return c->C; if (s > 32) return 0; return (uint8_t)((x >> (s - 1)) & 1); }
static inline uint8_t ASRRC(CPU *c, uint32_t x, uint32_t s) { s &= 0xFF; if (!s) return c->C; if (s >= 32) return x >> 31; return (uint8_t)(((int32_t)x >> (s - 1)) & 1); }
static inline uint8_t RORRC(CPU *c, uint32_t x, uint32_t s) { s &= 0xFF; if (!s) return c->C; return (uint8_t)(ROR(x, s & 31) >> 31); }
static inline uint32_t RBIT(uint32_t x) { uint32_t r = 0; for (int i = 0; i < 32; i++) r |= ((x >> i) & 1u) << (31 - i); return r; }

static inline uint32_t ADDF(CPU *c, uint32_t a, uint32_t b) {
    uint64_t u = (uint64_t)a + b; uint32_t r = (uint32_t)u;
    c->N = r >> 31; c->Z = r == 0; c->C = (uint8_t)(u >> 32); c->V = (uint8_t)((~(a ^ b) & (a ^ r)) >> 31); return r;
}
static inline uint32_t ADCF(CPU *c, uint32_t a, uint32_t b) {
    uint64_t u = (uint64_t)a + b + c->C; uint32_t r = (uint32_t)u;
    c->N = r >> 31; c->Z = r == 0; c->C = (uint8_t)(u >> 32); c->V = (uint8_t)((~(a ^ b) & (a ^ r)) >> 31); return r;
}
static inline uint32_t SUBF(CPU *c, uint32_t a, uint32_t b) {
    uint32_t r = a - b;
    c->N = r >> 31; c->Z = r == 0; c->C = a >= b; c->V = (uint8_t)(((a ^ b) & (a ^ r)) >> 31); return r;
}
static inline uint32_t SBCF(CPU *c, uint32_t a, uint32_t b) {
    uint64_t u = (uint64_t)a + (uint32_t)~b + c->C; uint32_t r = (uint32_t)u;
    c->N = r >> 31; c->Z = r == 0; c->C = (uint8_t)(u >> 32); c->V = (uint8_t)(((a ^ b) & (a ^ r)) >> 31); return r;
}

/* VFP: akses register sebagai float/double tanpa aliasing UB */
static inline float WF(const CPU *c_, int i) { float f; memcpy(&f, &c_->s[i], 4); return f; }
#define WF(i) WF(c, (i))
#define SF(i) WF(i)
static inline void SETSF_(CPU *c, int i, float f) { memcpy(&c->s[i], &f, 4); }
#define SETSF(i, f) SETSF_(c, (i), (f))
static inline double DF_(const CPU *c, int n) { double d; memcpy(&d, &c->s[2 * n], 8); return d; }
#define DF(n) DF_(c, (n))
static inline void SETDF_(CPU *c, int n, double d) { memcpy(&c->s[2 * n], &d, 8); }
#define SETDF(n, d) SETDF_(c, (n), (d))
static inline uint64_t DU_(const CPU *c, int n) { uint64_t v; memcpy(&v, &c->s[2 * n], 8); return v; }
#define DU(n) DU_(c, (n))
static inline void SETDU_(CPU *c, int n, uint64_t v) { memcpy(&c->s[2 * n], &v, 8); }
#define SETDU(n, v) SETDU_(c, (n), (v))

static inline void VCMP_(CPU *c, double a, double b) {
    if (a != a || b != b) { c->fN = 0; c->fZ = 0; c->fC = 1; c->fV = 1; }
    else if (a == b)      { c->fN = 0; c->fZ = 1; c->fC = 1; c->fV = 0; }
    else if (a < b)       { c->fN = 1; c->fZ = 0; c->fC = 0; c->fV = 0; }
    else                  { c->fN = 0; c->fZ = 0; c->fC = 1; c->fV = 0; }
}
#define VCMP(c, a, b) VCMP_((c), (double)(a), (double)(b))
static inline uint32_t FPSCR_GET(CPU *c) { return (c->fpscr & 0x0FFFFFFFu) | ((uint32_t)c->fN << 31) | ((uint32_t)c->fZ << 30) | ((uint32_t)c->fC << 29) | ((uint32_t)c->fV << 28); }
static inline void FPSCR_SET(CPU *c, uint32_t v) { c->fpscr = v; c->fN = v >> 31; c->fZ = (v >> 30) & 1; c->fC = (v >> 29) & 1; c->fV = (v >> 28) & 1; }

/* konversi float→int ala ARM (round-to-zero, saturasi, NaN→0) */
static inline int32_t CVT_S32(double d) { if (d != d) return 0; if (d >= 2147483647.0) return 2147483647; if (d <= -2147483648.0) return (int32_t)0x80000000; return (int32_t)d; }
static inline uint32_t CVT_U32(double d) { if (d != d || d <= 0.0) return 0; if (d >= 4294967295.0) return 0xFFFFFFFFu; return (uint32_t)d; }
static inline int32_t SAT16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
/* VMIN/VMAX NEON: NaN → NaN default */
static inline float FMIN(float a, float b) { if (a != a || b != b) return NAN; return a < b ? a : b; }
static inline float FMAX(float a, float b) { if (a != a || b != b) return NAN; return a > b ? a : b; }
/* VRSQRTE/VRECPE: estimasi presisi rendah di hardware; di sini nilai presisi penuh (ditandai di laporan) */
/* NEON selalu flush-to-zero: nilai subnormal diperlakukan sebagai nol */
static inline int NEON_IS_ZERO(float x) { return fabsf(x) < FLT_MIN; }
static inline float FRSQRTE(float x) { return NEON_IS_ZERO(x) ? copysignf(INFINITY, x) : 1.0f / sqrtf(x); }
static inline float FRECPE(float x) { return NEON_IS_ZERO(x) ? copysignf(INFINITY, x) : 1.0f / x; }
/* VRECPS/VRSQRTS: menurut arsitektur ARM, 0 x tak hingga menghasilkan 2.0 / 1.5, bukan NaN */
static inline int NEON_ZERO_TIMES_INF(float a, float b) { return (isinf(a) && NEON_IS_ZERO(b)) || (NEON_IS_ZERO(a) && isinf(b)); }
static inline float FRECPS(float a, float b) { return NEON_ZERO_TIMES_INF(a, b) ? 2.0f : 2.0f - a * b; }
static inline float FRSQRTS(float a, float b) { return NEON_ZERO_TIMES_INF(a, b) ? 1.5f : (3.0f - a * b) * 0.5f; }

/* ldrex/strex: monitor per-CPU + CAS host. Beda dari hardware: ABA tidak terdeteksi (umum untuk emulasi). */
static inline uint32_t EXCL_MON(CPU *c, uint32_t a) { c->excl_addr = a; c->excl_valid = 1; c->excl_val = __atomic_load_n((uint32_t *)(MEM + a), __ATOMIC_SEQ_CST); return a; }
static inline uint32_t STREX(CPU *c, uint32_t a, uint32_t v) {
    if (!c->excl_valid || c->excl_addr != a) return 1;
    c->excl_valid = 0;
    uint32_t exp = c->excl_val;
    return __atomic_compare_exchange_n((uint32_t *)(MEM + a), &exp, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? 0 : 1;
}
static inline uint64_t LDREXD(CPU *c, uint32_t a) {
    c->excl_addr = a; c->excl_valid = 2;
    uint64_t v = __atomic_load_n((uint64_t *)(MEM + a), __ATOMIC_SEQ_CST);
    c->excl_val = (uint32_t)v; c->excl_val_hi = (uint32_t)(v >> 32);
    return v;
}
static inline uint32_t STREXD(CPU *c, uint32_t a, uint64_t v) {
    if (c->excl_valid != 2 || c->excl_addr != a) return 1;
    c->excl_valid = 0;
    uint64_t exp = ((uint64_t)c->excl_val_hi << 32) | c->excl_val;
    return __atomic_compare_exchange_n((uint64_t *)(MEM + a), &exp, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? 0 : 1;
}
static inline uint32_t STREX16(CPU *c, uint32_t a, uint32_t v) {
    if (!c->excl_valid || c->excl_addr != a) return 1;
    c->excl_valid = 0;
    uint16_t exp = (uint16_t)c->excl_val;
    return __atomic_compare_exchange_n((uint16_t *)(MEM + a), &exp, (uint16_t)v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? 0 : 1;
}
uint32_t rt_tpidruro(CPU *c);
/* half-precision IEEE (FPSCR.AHP=0): konversi tepat, NaN/Inf dipertahankan, round-to-nearest-even */
static inline float HALF_TO_F32(uint16_t h) {
    uint32_t s = (uint32_t)(h & 0x8000u) << 16, e = (h >> 10) & 0x1F, m = h & 0x3FF, b;
    if (e == 0) { if (!m) b = s; else { e = 127 - 15 + 1; while (!(m & 0x400)) { m <<= 1; e--; } m &= 0x3FF; b = s | (e << 23) | (m << 13); } }
    else if (e == 31) b = s | 0x7F800000u | (m << 13);
    else b = s | ((e + 127 - 15) << 23) | (m << 13);
    float f; memcpy(&f, &b, 4); return f;
}
static inline uint32_t F32_TO_HALF(float f) {
    uint32_t x; memcpy(&x, &f, 4);
    uint32_t s = (x >> 16) & 0x8000u; int32_t e = (int32_t)((x >> 23) & 0xFF) - 127 + 15; uint32_t m = x & 0x7FFFFFu;
    if (((x >> 23) & 0xFF) == 0xFF) return s | 0x7C00u | (m ? 0x200u | (m >> 13) : 0);
    if (e >= 31) return s | 0x7C00u;
    if (e <= 0) { if (e < -10) return s; m |= 0x800000u; uint32_t sh = (uint32_t)(14 - e); uint32_t r = m >> sh, rem = m & ((1u << sh) - 1), half = 1u << (sh - 1);
        if (rem > half || (rem == half && (r & 1))) r++; return s | r; }
    uint32_t r = s | ((uint32_t)e << 10) | (m >> 13), rem = m & 0x1FFF;
    if (rem > 0x1000 || (rem == 0x1000 && (r & 1))) r++;
    return r;
}
static inline uint32_t STREX8(CPU *c, uint32_t a, uint32_t v) {
    if (!c->excl_valid || c->excl_addr != a) return 1;
    c->excl_valid = 0;
    uint8_t exp = (uint8_t)c->excl_val;
    return __atomic_compare_exchange_n(MEM + a, &exp, (uint8_t)v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? 0 : 1;
}
