/* hle_apputil.c — SceAppUtil / SceAppMgr / SceSysmodule / ScePower / SceRtc dasar.
   Konstanta dari vita-headers psp2/apputil.h, psp2/system_param.h. */
#include "recomp_funcs.h"
#include "hle_util.h"
#include <stdio.h>
#include <stdlib.h>

static int env_int(const char *k, int def) { const char *v = getenv(k); return v ? atoi(v) : def; }

void hlen_sceAppUtilInit(CPU *c) {          /* (initParam*, bootParam*) — bootParam diisi 0 (boot normal) */
    if (c->r[1]) memset(MEM + c->r[1], 0, 0x28);
    c->r[0] = 0;
}
void hlen_sceAppUtilShutdown(CPU *c) { c->r[0] = 0; }
void hlen_sceAppUtilSystemParamGetInt(CPU *c) {   /* (paramId, int*) */
    int v = 0;
    switch (c->r[0]) {
    case 1: v = env_int("SENRAN_LANG", 1); break;          /* SCE_SYSTEM_PARAM_ID_LANG: 1 = ENGLISH_US */
    case 2: v = env_int("SENRAN_ENTER", 1); break;         /* ENTER_BUTTON: 1 = CROSS */
    case 4: v = 0; break;                                  /* DATE_FORMAT */
    case 5: v = 0; break;                                  /* TIME_FORMAT */
    case 6: v = 0; break;                                  /* TIME_ZONE (menit) */
    case 7: v = 0; break;                                  /* DAYLIGHT_SAVINGS */
    default: fprintf(stderr, "[apputil] SystemParamGetInt id %u belum dikenal\n", c->r[0]); c->r[0] = 0x80100600u; return; /* ERROR_PARAMETER */
    }
    ST32(c->r[1], (uint32_t)v); c->r[0] = 0;
}
void hlen_sceAppUtilSystemParamGetString(CPU *c) {  /* (paramId, buf, size) */
    const char *s = c->r[0] == 3 ? (getenv("SENRAN_USER") ? getenv("SENRAN_USER") : "Player") : "";
    uint32_t n = c->r[2];
    if (n) { strncpy((char *)MEM + c->r[1], s, n - 1); MEM[c->r[1] + n - 1] = 0; }
    c->r[0] = 0;
}
void hlen_sceAppUtilReceiveAppEvent(CPU *c) {  /* tidak ada event: type = 0 (nilai tipe event belum ada di vita-headers; 0 dipakai sebagai "tanpa event") */
    memset(MEM + c->r[0], 0, 0x404); c->r[0] = 0;
}
