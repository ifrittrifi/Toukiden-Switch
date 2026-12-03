/* hle_libc_mem.c — SceLibc: fungsi memori/string murni (semantik C standar, pointer guest 32-bit). */
#include "recomp_funcs.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define P(x) ((char *)(MEM + (uint32_t)(x)))
#define A0 c->r[0]
#define A1 c->r[1]
#define A2 c->r[2]
#define G(p) ((uint32_t)((uint8_t *)(p) - MEM))

void hlen_memset(CPU *c) { memset(P(A0), (int)A1, A2); }                       /* memset */
void hlen_memcpy(CPU *c) { memcpy(P(A0), P(A1), A2); }                         /* memcpy */
void hlen_memmove(CPU *c) { memmove(P(A0), P(A1), A2); }                        /* memmove */
void hlen_memcmp(CPU *c) { A0 = (uint32_t)memcmp(P(A0), P(A1), A2); }          /* memcmp */
void hlen_memchr(CPU *c) { char *r = memchr(P(A0), (int)A1, A2); A0 = r ? G(r) : 0; } /* memchr */
void hlen_strlen(CPU *c) { A0 = (uint32_t)strlen(P(A0)); }                    /* strlen */
void hlen_strcmp(CPU *c) { A0 = (uint32_t)strcmp(P(A0), P(A1)); }              /* strcmp */
void hlen_strncmp(CPU *c) { A0 = (uint32_t)strncmp(P(A0), P(A1), A2); }         /* strncmp */
void hlen_strcpy(CPU *c) { strcpy(P(A0), P(A1)); }                             /* strcpy */
void hlen_strncpy(CPU *c) { strncpy(P(A0), P(A1), A2); }                        /* strncpy */
void hlen_strcat(CPU *c) { strcat(P(A0), P(A1)); }                             /* strcat */
void hlen_strncat(CPU *c) { strncat(P(A0), P(A1), A2); }                        /* strncat */
void hlen_strchr(CPU *c) { char *r = strchr(P(A0), (int)A1); A0 = r ? G(r) : 0; }   /* strchr */
void hlen_strrchr(CPU *c) { char *r = strrchr(P(A0), (int)A1); A0 = r ? G(r) : 0; }  /* strrchr */
void hlen_strstr(CPU *c) { char *r = strstr(P(A0), P(A1)); A0 = r ? G(r) : 0; }     /* strstr */
void hlen_sceClibMemcmp(CPU *c) { A0 = (uint32_t)memcmp(P(A0), P(A1), A2); }
void hlen_sceClibMemmove(CPU *c) { memmove(P(A0), P(A1), A2); }
void hlen_sceClibStrchr(CPU *c) { char *r = strchr(P(A0), (int)A1); A0 = r ? G(r) : 0; }
void hlen_sceClibStrcmp(CPU *c) { A0 = (uint32_t)strcmp(P(A0), P(A1)); }
void hlen_sceClibStrncasecmp(CPU *c) { A0 = (uint32_t)strncasecmp(P(A0), P(A1), A2); }
void hlen_sceClibStrtoll(CPU *c) {             /* (nptr, endptr, base) -> int64 di r0:r1 */
    char *end = NULL; const long long v = strtoll(P(A0), &end, (int)A2);
    if (A1) ST32(A1, G(end));
    A0 = (uint32_t)(uint64_t)v; A1 = (uint32_t)((uint64_t)v >> 32);
}
void hlen_abs(CPU *c) { A0 = (uint32_t)abs((int32_t)A0); }                  /* abs */
