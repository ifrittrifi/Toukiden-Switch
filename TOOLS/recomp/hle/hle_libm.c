/* hle_libm.c — SceLibm fungsi standar. ABI Vita hard-float: argumen/hasil float di s0,s1; double di d0,d1
   (terverifikasi: pemanggil tanf menaruh argumen di s0, mis. 0x81221AFA). */
#include "recomp_funcs.h"
static inline float AF(CPU *c, int i) { float f; memcpy(&f, &c->s[i], 4); return f; }
static inline void RF(CPU *c, float f) { memcpy(&c->s[0], &f, 4); }
static inline double AD(CPU *c, int n) { double d; memcpy(&d, &c->s[2 * n], 8); return d; }
static inline void RD(CPU *c, double d) { memcpy(&c->s[0], &d, 8); }

void hlen_acosf(CPU *c) { RF(c, acosf(AF(c, 0))); }            /* acosf */
void hlen_asinf(CPU *c) { RF(c, asinf(AF(c, 0))); }            /* asinf */
void hlen_atan2f(CPU *c) { RF(c, atan2f(AF(c, 0), AF(c, 1))); } /* atan2f */
void hlen_atan(CPU *c) { RD(c, atan(AD(c, 0))); }             /* atan (double) */
void hlen_expf(CPU *c) { RF(c, expf(AF(c, 0))); }             /* expf */
void hlen_powf(CPU *c) { RF(c, powf(AF(c, 0), AF(c, 1))); }   /* powf */
void hlen_fabsf(CPU *c) { RF(c, fabsf(AF(c, 0))); }            /* fabsf */
void hlen_hypotf(CPU *c) { RF(c, hypotf(AF(c, 0), AF(c, 1))); } /* hypotf */
void hlen_tanf(CPU *c) { RF(c, tanf(AF(c, 0))); }             /* tanf */
void hlen_sqrtf(CPU *c) { RF(c, sqrtf(AF(c, 0))); }            /* sqrtf */
void hlen_floorf(CPU *c) { RF(c, floorf(AF(c, 0))); }           /* floorf */
/* _Sinx, _FSinx, _FDtest, _FLog: internal Dinkumware, semantik parameter belum diverifikasi → belum diimplementasi */
