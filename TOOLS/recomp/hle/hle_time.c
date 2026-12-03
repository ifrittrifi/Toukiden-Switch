/* hle_time.c — SceRtcUser dan fungsi waktu/proses SceProcessmgr.
   Acuan: vita-headers (psp2/rtc.h, psp2common/kernel/processmgr.h); perilaku Vita3K SceRtc/SceProcessmgr (GPL-2.0, commit 3220343).
   Tick = mikrodetik sejak 0001-01-01 UTC. Zona waktu mengikuti host (TZ). */
#define _GNU_SOURCE
#include "recomp_funcs.h"
#include "recomp_vars.h"
#include "hle_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define RTC_UNIX_EPOCH   62135596800000000ull
#define RTC_ERR_POINTER  0x80251001u  /* SCE_RTC_ERROR_INVALID_POINTER */
#define RTC_ERR_VALUE    0x80251002u  /* SCE_RTC_ERROR_INVALID_VALUE */
#define KERN_ERR_ARG     0x80020005u
#define RET(v) do { c->r[0] = (uint32_t)(v); return; } while (0)

static uint64_t real_us(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
static uint64_t mono_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
static uint64_t start_us;
__attribute__((constructor)) static void time_start(void) { start_us = mono_us(); }
static void st64(uint32_t a, uint64_t v) { ST32(a, (uint32_t)v); ST32(a + 4, (uint32_t)(v >> 32)); }

/* SceDateTime: u16 year, month, day, hour, minute, second; u32 microsecond */
void hlen_sceRtcGetCurrentClockLocalTime(CPU *c) {
    uint32_t p = c->r[0]; if (!p) RET(RTC_ERR_POINTER);
    uint64_t us = real_us(); time_t s = (time_t)(us / 1000000u); struct tm m; localtime_r(&s, &m);
    ST16(p, m.tm_year + 1900); ST16(p + 2, m.tm_mon + 1); ST16(p + 4, m.tm_mday);
    ST16(p + 6, m.tm_hour); ST16(p + 8, m.tm_min); ST16(p + 10, m.tm_sec); ST32(p + 12, (uint32_t)(us % 1000000u));
    RET(0);
}
void hlen_sceRtcGetCurrentTick(CPU *c) { if (!c->r[0]) RET(RTC_ERR_POINTER); st64(c->r[0], real_us() + RTC_UNIX_EPOCH); RET(0); }
void hlen_sceRtcGetCurrentNetworkTick(CPU *c) { hlen_sceRtcGetCurrentTick(c); }   /* sama seperti Vita3K */
/* pengganti timegm() dan tm_gmtoff (tidak ada di newlib Switch): detik epoch dari tm yang dianggap UTC */
static int64_t utc_seconds(const struct tm *m) {
    int64_t y = (int64_t)m->tm_year + 1900 + m->tm_mon / 12; int mon = m->tm_mon % 12;
    if (mon < 0) { mon += 12; y--; }
    mon += 1; y -= mon <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + m->tm_mday - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + m->tm_hour * 3600ll + m->tm_min * 60ll + m->tm_sec;
}
/* "YYYY-MM-DDTHH:MM:SS[.frac](Z|±HH:MM)" → tick UTC */
void hlen_sceRtcParseRFC3339(CPU *c) {
    if (!c->r[0] || !c->r[1]) RET(RTC_ERR_POINTER);
    const char *s = GSTR(c->r[1]); struct tm m; memset(&m, 0, sizeof m); int n = 0;
    if (sscanf(s, "%4d-%2d-%2d%*1[Tt ]%2d:%2d:%2d%n", &m.tm_year, &m.tm_mon, &m.tm_mday, &m.tm_hour, &m.tm_min, &m.tm_sec, &n) != 6 || !n) RET(RTC_ERR_VALUE);
    m.tm_year -= 1900; m.tm_mon -= 1; s += n;
    uint32_t frac = 0, scale = 100000;
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) { frac += (uint32_t)(*s - '0') * scale; scale /= 10; }
    int off = 0;
    if (*s == '+' || *s == '-') { int h, mi; if (sscanf(s + 1, "%2d:%2d", &h, &mi) != 2) RET(RTC_ERR_VALUE); off = (*s == '-' ? -1 : 1) * (h * 3600 + mi * 60); }
    else if (*s != 'Z' && *s != 'z') RET(RTC_ERR_VALUE);
    int64_t unix_s = utc_seconds(&m) - off;
    st64(c->r[0], (uint64_t)(unix_s * 1000000ll + frac) + RTC_UNIX_EPOCH); RET(0);
}

/* SceDateTime <-> tick, tanpa zona waktu */
void hlen_sceRtcSetTick(CPU *c) {                 /* (SceDateTime*, const SceRtcTick*) */
    if (!c->r[0] || !c->r[1]) RET(RTC_ERR_POINTER);
    int64_t t = (int64_t)(((uint64_t)LD32(c->r[1]) | (uint64_t)LD32(c->r[1] + 4) << 32) - RTC_UNIX_EPOCH);
    int64_t sec = t / 1000000, us = t % 1000000;
    if (us < 0) { us += 1000000; sec--; }
    time_t s = (time_t)sec; struct tm m;
    if (!gmtime_r(&s, &m)) RET(RTC_ERR_VALUE);
    uint32_t p = c->r[0];
    ST16(p, m.tm_year + 1900); ST16(p + 2, m.tm_mon + 1); ST16(p + 4, m.tm_mday);
    ST16(p + 6, m.tm_hour); ST16(p + 8, m.tm_min); ST16(p + 10, m.tm_sec); ST32(p + 12, (uint32_t)us);
    RET(0);
}
void hlen_sceRtcGetTick(CPU *c) {                 /* (const SceDateTime*, SceRtcTick*) */
    if (!c->r[0] || !c->r[1]) RET(RTC_ERR_POINTER);
    uint32_t p = c->r[0];
    struct tm m; memset(&m, 0, sizeof m);
    m.tm_year = (int)LD16(p) - 1900; m.tm_mon = (int)LD16(p + 2) - 1; m.tm_mday = LD16(p + 4);
    m.tm_hour = LD16(p + 6); m.tm_min = LD16(p + 8); m.tm_sec = LD16(p + 10);
    st64(c->r[1], (uint64_t)(utc_seconds(&m) * 1000000ll + LD32(p + 12)) + RTC_UNIX_EPOCH);
    RET(0);
}
/* tick tujuan = tick asal + jumlah * satuan */
static void tick_add(CPU *c, int64_t amount, int64_t unit_us) {
    if (!c->r[0] || !c->r[1]) RET(RTC_ERR_POINTER);
    uint64_t t = (uint64_t)LD32(c->r[1]) | (uint64_t)LD32(c->r[1] + 4) << 32;
    st64(c->r[0], t + (uint64_t)(amount * unit_us));
    RET(0);
}
void hlen_sceRtcTickAddMinutes(CPU *c) { tick_add(c, (int64_t)((uint64_t)c->r[2] | (uint64_t)c->r[3] << 32), 60000000ll); }
void hlen_sceRtcTickAddHours(CPU *c) { tick_add(c, (int32_t)c->r[2], 3600000000ll); }

/* SceKernelClock 64-bit (r0:r1): mikrodetik sejak proses mulai */
void hlen_sceKernelLibcClock(CPU *c) { uint64_t v = mono_us() - start_us; c->r[0] = (uint32_t)v; c->r[1] = (uint32_t)(v >> 32); }
void hlen_sceKernelLibcTime(CPU *c) { uint32_t s = (uint32_t)(real_us() / 1000000u); if (c->r[0]) ST32(c->r[0], s); RET(s); }
void hlen_sceKernelLibcGettimeofday(CPU *c) {    /* (timeval{sec,usec}*, timezone{minuteswest,dsttime}*) */
    uint64_t us = real_us();
    if (c->r[0]) { ST32(c->r[0], (uint32_t)(us / 1000000u)); ST32(c->r[0] + 4, (uint32_t)(us % 1000000u)); }
    if (c->r[1]) { time_t s = (time_t)(us / 1000000u); struct tm m; localtime_r(&s, &m); ST32(c->r[1], (uint32_t)(int32_t)(-(utc_seconds(&m) - (int64_t)s) / 60)); ST32(c->r[1] + 4, m.tm_isdst > 0); }
    RET(0);
}
/* tm guest: 9 x int32 */
static void put_tm(uint32_t p, const struct tm *m) {
    const int v[9] = { m->tm_sec, m->tm_min, m->tm_hour, m->tm_mday, m->tm_mon, m->tm_year, m->tm_wday, m->tm_yday, m->tm_isdst };
    for (int i = 0; i < 9; i++) ST32(p + 4 * i, (uint32_t)v[i]);
}
static void conv_r(CPU *c, int local) {          /* (const time_t*, tm*) → tm* */
    if (!c->r[0] || !c->r[1]) RET(0);
    time_t s = (time_t)LD32(c->r[0]); struct tm m;
    if (local) localtime_r(&s, &m); else gmtime_r(&s, &m);
    put_tm(c->r[1], &m); RET(c->r[1]);
}
void hlen_sceKernelLibcLocaltime_r(CPU *c) { conv_r(c, 1); }
void hlen_sceKernelLibcGmtime_r(CPU *c) { conv_r(c, 0); }
void hlen_sceKernelLibcMktime(CPU *c) {          /* (tm*, time_t*) */
    uint32_t p = c->r[0]; if (!p) RET(KERN_ERR_ARG);
    struct tm m; memset(&m, 0, sizeof m);
    int *f[9] = { &m.tm_sec, &m.tm_min, &m.tm_hour, &m.tm_mday, &m.tm_mon, &m.tm_year, &m.tm_wday, &m.tm_yday, &m.tm_isdst };
    for (int i = 0; i < 9; i++) *f[i] = (int32_t)LD32(p + 4 * i);
    time_t s = mktime(&m); put_tm(p, &m);
    if (c->r[1]) ST32(c->r[1], (uint32_t)s);
    RET(0);
}

void hlen_sceKernelGetProcessParam(CPU *c) { RET(RECOMP_EBOOT_PROCESS_PARAM); }   /* dibaca dari eboot saat menaut */
/* handle tty standar */
void hlen_sceKernelGetStdin(CPU *c) { RET(0x20000); }
void hlen_sceKernelGetStdout(CPU *c) { RET(0x20001); }
void hlen_sceKernelGetStderr(CPU *c) { RET(0x20002); }
void hlen_sceKernelCallAbortHandler(CPU *c) { fprintf(stderr, "[guest] sceKernelCallAbortHandler(%08X, %08X) lr=%08X\n", c->r[0], c->r[1], c->r[14]); abort(); }

void hlen_sceRtcConvertUtcToLocalTime(CPU *c) {  /* (const SceRtcTick *utc, SceRtcTick *local) */
    uint64_t t = (uint64_t)LD32(c->r[0]) | ((uint64_t)LD32(c->r[0] + 4) << 32);
    time_t s = (time_t)((t - RTC_UNIX_EPOCH) / 1000000u); struct tm m; localtime_r(&s, &m);
    st64(c->r[1], t + (uint64_t)((utc_seconds(&m) - (int64_t)s) * 1000000)); c->r[0] = 0;
}
