/* hle_sys.c — ScePower, SceSysmodule, SceCtrl, SceTouch, SceMotion (dasar).
   Struktur & konstanta: vita-headers; nilai panel sentuh: Vita3K SceTouch (front 1920x1088, back Y 108..889).
   Input: lapisan platform mengisi hle_input_state (Switch: switch_input.c; host: kosong). */
#include "recomp_funcs.h"
#include "hle_util.h"
#include <time.h>
#include <string.h>
#include <stdlib.h>

typedef struct { uint32_t buttons; uint8_t lx, ly, rx, ry, touch; } HleInput;   /* touch: bit0 ikon lari, bit1 demon hand */
HleInput hle_input_state = { 0, 128, 128, 128, 128, 0 };

void hlen_scePowerSetConfigurationMode(CPU *c) { c->r[0] = 0; }

/* sysmodule: modul HLE selalu tersedia */
#define MAX_MOD 64
static uint32_t loaded[MAX_MOD]; static int nloaded;
void hlen_sceSysmoduleLoadModule(CPU *c) { if (nloaded < MAX_MOD) loaded[nloaded++] = c->r[0]; c->r[0] = 0; }
void hlen_sceSysmoduleUnloadModule(CPU *c) { for (int i = 0; i < nloaded; i++) if (loaded[i] == c->r[0]) loaded[i] = 0xFFFFFFFFu; c->r[0] = 0; }
void hlen_sceSysmoduleIsLoaded(CPU *c) { uint32_t id = c->r[0]; c->r[0] = 0x805A1001u; for (int i = 0; i < nloaded; i++) if (loaded[i] == id) c->r[0] = 0; } /* SCE_SYSMODULE_ERROR_UNLOADED */

/* ctrl */
void hle_scan_poll(uint32_t buttons);   /* hle_scan.c */
void hle_dump_poll(uint32_t buttons);   /* hle_dump.c */
void hle_focus_tick(void);   /* hle_focus.c */
static int hle_focus_enabled(void) { static int on = -1; if (on < 0) on = getenv("SENRAN_FOCUS_MULT") || getenv("SENRAN_FOCUS_RATE") || getenv("SENRAN_FOCUS_NODELAY"); return on; }
static int hle_dump_enabled(void) { static int on = -1; if (on < 0) on = getenv("SENRAN_CHEATDUMP") != NULL; return on; }
static int hle_scan_enabled(void) { static int on = -1; if (on < 0) on = getenv("SENRAN_MEMSCAN") != NULL; return on; }
static uint32_t ctrl_mode;
#ifdef __SWITCH__
void switch_input_poll(void);
#endif
void hlen_sceCtrlSetSamplingMode(CPU *c) { uint32_t prev = ctrl_mode; ctrl_mode = c->r[0]; c->r[0] = prev; }
void hlen_sceCtrlReadBufferPositive(CPU *c) {   /* (port, SceCtrlData*, count) — SceCtrlData 0x20 byte */
    uint32_t p = c->r[1]; int n = (int)c->r[2];
#ifdef __SWITCH__
    switch_input_poll();
#endif
    if (hle_scan_enabled()) hle_scan_poll(hle_input_state.buttons);
    if (hle_dump_enabled()) hle_dump_poll(hle_input_state.buttons);
    if (hle_focus_enabled()) hle_focus_tick();
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t us = (uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000;
    for (int i = 0; i < n; i++) {
        uint32_t d = p + 0x20u * i;
        memset(MEM + d, 0, 0x20);
        ST32(d, (uint32_t)us); ST32(d + 4, (uint32_t)(us >> 32));
        ST32(d + 8, hle_input_state.buttons);
        uint8_t digital = ctrl_mode == 0;   /* SCE_CTRL_MODE_DIGITAL: stick netral */
        MEM[d + 12] = digital ? 128 : hle_input_state.lx; MEM[d + 13] = digital ? 128 : hle_input_state.ly;
        MEM[d + 14] = digital ? 128 : hle_input_state.rx; MEM[d + 15] = digital ? 128 : hle_input_state.ry;
    }
    c->r[0] = (uint32_t)n;
}

/* touch: panel front/back, belum ada sentuhan */
void hlen_sceTouchGetPanelInfo(CPU *c) {       /* (port, SceTouchPanelInfo*) 0x30 byte */
    uint32_t p = c->r[1]; memset(MEM + p, 0, 0x30);
    ST16(p + 4, 1919); ST16(p + 6, c->r[0] == 1 ? 889 : 1087); ST16(p + 2, c->r[0] == 1 ? 108 : 0);
    ST16(p + 12, 1919); ST16(p + 14, 1087); MEM[p + 16] = 1; MEM[p + 17] = 128;
    c->r[0] = 0;
}
void hlen_sceTouchSetSamplingState(CPU *c) { c->r[0] = 0; }
/* Sentuhan tiruan di panel depan (1920x1088) selama tombolnya ditahan.
   0: ikon lari di tepi kanan layar; 1: tengah layar (demon hand cukup menyentuh layar). */
static const uint16_t touch_point[2][2] = { { 1872, 584 }, { 960, 544 } };
void hlen_sceTouchRead(CPU *c) {               /* (port, SceTouchData*, nBufs) SceTouchData 0x90 byte, laporan 0x10 byte */
    uint32_t port = c->r[0], p = c->r[1]; int n = (int)c->r[2];
    static uint8_t before, id[2], next_id;
    const uint8_t now = port == 0 ? hle_input_state.touch : 0;
    if (port == 0) {
        for (int i = 0; i < 2; i++) if ((now & ~before) & (1u << i)) id[i] = next_id++ & 127;   /* sentuhan baru, id baru */
        before = now;
    }
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t us = (uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000;
    for (int k = 0; k < n; k++) {
        uint32_t d = p + 0x90u * k, count = 0;
        memset(MEM + d, 0, 0x90);
        ST32(d, (uint32_t)us); ST32(d + 4, (uint32_t)(us >> 32));
        for (int i = 0; i < 2; i++) {
            if (!(now & (1u << i))) continue;
            uint32_t r = d + 0x10 + 0x10 * count++;
            MEM[r] = id[i]; MEM[r + 1] = 128;
            ST16(r + 2, touch_point[i][0]); ST16(r + 4, touch_point[i][1]);
        }
        ST32(d + 12, count);
    }
    c->r[0] = (uint32_t)n;
}

/* motion: sampling tanpa sensor (state nol) */
void hlen_sceMotionReset(CPU *c) { c->r[0] = 0; }
void hlen_sceMotionStartSampling(CPU *c) { c->r[0] = 0; }
void hlen_sceMotionStopSampling(CPU *c) { c->r[0] = 0; }
void hlen_sceMotionGetState(CPU *c) { memset(MEM + c->r[0], 0, 0xF8); c->r[0] = 0; }

void hlen_sceCtrlReadBufferPositive2(CPU *c) { hlen_sceCtrlReadBufferPositive(c); }
void hlen_sceCtrlGetWirelessControllerInfo(CPU *c) { memset(MEM + c->r[0], 0, 16); c->r[0] = 0; } /* tidak ada kontroler nirkabel */
