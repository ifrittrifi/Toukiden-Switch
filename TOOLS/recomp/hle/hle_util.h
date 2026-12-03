#pragma once
#include "recomp_rt.h"
#define GSTR(a) ((const char *)(MEM + (uint32_t)(a)))
/* argumen ke-(5+i) AAPCS: di stack guest saat panggilan */
#define STACK_ARG(c, i) LD32((c)->r[13] + 4u * (i))
/* pembaca argumen variadik AAPCS (base standard, tanpa VFP): r(start)..r3 lalu stack; 64-bit selaras 8 */
typedef struct { CPU *c; int reg; uint32_t sp; } VaGuest;
static inline void va_init(VaGuest *v, CPU *c, int first_reg) { v->c = c; v->reg = first_reg; v->sp = c->r[13]; }
static inline uint32_t va_u32(VaGuest *v) { if (v->reg < 4) return v->c->r[v->reg++]; uint32_t x = LD32(v->sp); v->sp += 4; return x; }
static inline uint64_t va_u64(VaGuest *v) {
    if (v->reg < 4) { if (v->reg & 1) v->reg++; }
    if (v->reg < 4) { uint64_t lo = v->c->r[v->reg], hi = v->c->r[v->reg + 1]; v->reg += 2; return lo | (hi << 32); }
    v->reg = 4; v->sp = (v->sp + 7) & ~7u;
    uint64_t lo = LD32(v->sp), hi = LD32(v->sp + 4); v->sp += 8; return lo | (hi << 32);
}
/* jalur guest ("app0:...") → jalur host (hle_io.c) */
void hle_map_path(const char *g, char *out, size_t cap);
int hle_host_fd(uint32_t guest_fd);
int guest_vformat(char *out, size_t cap, const char *fmt, VaGuest *v);
void hlen_snprintf(CPU *c);
