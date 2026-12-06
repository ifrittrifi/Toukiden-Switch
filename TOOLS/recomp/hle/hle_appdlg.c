/* hle_appdlg.c — SceAppUtil (save data), SceAppMgr, SceCommonDialog (save/pesan/keyboard, dijawab otomatis), sceIoWrite.
   Layout struktur dan konstanta: vita-headers; alur dialog: Vita3K SceCommonDialog/SceAppUtil (GPL-2.0, commit 3220343).
   Jawaban otomatis: OK/YES. Konfirmasi pada dialog HAPUS save dijawab NO agar save tidak terhapus sendiri.
   Save disimpan di $SENRAN_DATA_ROOT/savedata0/. SENRAN_TRACE_DIALOG=1 mencetak teks dialog. */
#include "recomp_funcs.h"
#include "hle_util.h"
#include "guest_heap.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include "guest_io.h"
void hle_cheat_undo(const char *path, uint8_t *snap, uint32_t size, uint64_t offset);   /* hle_cheat.c */

#define RET(v) do { c->r[0] = (uint32_t)(v); return; } while (0)
#define OK(n)  void hlen_##n(CPU *c) { c->r[0] = 0; }
#define APPUTIL_ERR_PARAM      0x80100600u
#define APPUTIL_ERR_NO_SLOT    0x80100641u
#define APPUTIL_ERR_NO_SPACE   0x80100643u
#define DLG_ERR_BUSY           0x80020401u
#define DLG_ERR_NULL           0x80020402u
#define DLG_ERR_NOT_RUNNING    0x80020404u
#define DLG_ERR_NOT_SUPPORTED  0x80020405u
#define DLG_ERR_NOT_FINISHED   0x80020410u
#define DLG_ERR_NOT_IN_USE     0x80020411u
#define SLOT_MAX      256u
#define SLOTPARAM_LEN 0x34Cu
enum { ST_NONE = 0, ST_RUNNING = 1, ST_FINISHED = 2 };
enum { BTN_INVALID = 0, BTN_YES = 1, BTN_NO = 2 };

static int tracing(void) { static int t = -1; if (t < 0) t = getenv("SENRAN_TRACE_DIALOG") != NULL; return t; }

/* ---- berkas save */
static int save_path(const char *rel, char *out, size_t cap) {   /* 0 = jalur ditolak */
    const char *col = strchr(rel, ':'); if (col) rel = col + 1;
    while (*rel == '/') rel++;
    for (const char *p = rel; (p = strstr(p, "..")); p += 2)
        if ((p == rel || p[-1] == '/') && (!p[2] || p[2] == '/')) return 0;
    char g[600]; snprintf(g, sizeof g, "savedata0:%s", rel);
    hle_map_path(g, out, cap); return 1;
}
static void make_parents(char *path) {
    for (char *p = path + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(path, 0777); *p = '/'; }
}
static void slot_file(uint32_t id, char *out, size_t cap) { char n[32]; snprintf(n, sizeof n, "SlotParam_%u.bin", id); save_path(n, out, cap); }
static int slot_read(uint32_t id, uint8_t *buf) {
    char p[1024]; slot_file(id, p, sizeof p); FILE *f = fopen(p, "rb"); if (!f) return 0;
    size_t n = fread(buf, 1, SLOTPARAM_LEN, f); fclose(f); return n == SLOTPARAM_LEN;
}
static int slot_write(uint32_t id, const uint8_t *buf) {
    char p[1024]; slot_file(id, p, sizeof p); make_parents(p); FILE *f = fopen(p, "wb"); if (!f) return 0;
    size_t n = fwrite(buf, 1, SLOTPARAM_LEN, f); return (fclose(f) == 0) && n == SLOTPARAM_LEN;
}

/* SaveDataFileSlot {id, slotParam*, reserved}; SaveItem 0x40 {path, buf, bufSize, pad, offset64 @16, mode @24} */
void hlen_sceAppUtilSaveDataDataSave(CPU *c) {   /* (slot*, files*, num, mount*, requiredKiB* [sp]) */
    uint32_t slot = c->r[0], files = c->r[1], num = c->r[2], req = STACK_ARG(c, 0);
    if (slot && LD32(slot) >= SLOT_MAX) RET(APPUTIL_ERR_PARAM);
    if (req) ST32(req, 0);
    for (uint32_t i = 0; i < num; i++) {
        uint32_t it = files + 0x40 * i, buf = LD32(it + 4), size = LD32(it + 8), mode = LD32(it + 24);
        uint64_t off = (uint64_t)LD32(it + 16) | ((uint64_t)LD32(it + 20) << 32);
        char p[1024]; if (!LD32(it) || !save_path(GSTR(LD32(it)), p, sizeof p)) RET(APPUTIL_ERR_PARAM);
        make_parents(p);
        if (mode == 2) { mkdir(p, 0777); continue; }                      /* DIRECTORY */
        int fd = open(p, O_WRONLY | O_CREAT, 0666); if (fd < 0) RET(APPUTIL_ERR_NO_SPACE);
        /* salin dulu ke buffer host: pwrite langsung dari memori guest mengunci halaman guest (IPC); thread guest lain yang menulis
           halaman itu saat penyimpanan jalan memicu fault izin (crash di layar hasil, alamat guest 0x819f7b34 dua kali) */
        int bad = 0;
        if (buf && size) {
            void *snap = malloc(size);
            if (!snap) bad = 1;
            else { memcpy(snap, MEM + buf, size); hle_cheat_undo(p, snap, size, off); bad = pwrite(fd, snap, size, (off_t)off) != (ssize_t)size; free(snap); }
        }
        if (mode == 1 && ftruncate(fd, (off_t)(off + size))) bad = 1;     /* FILE_TRUNCATE */
        if (close(fd) || bad) RET(APPUTIL_ERR_NO_SPACE);
    }
    if (slot) {
        uint32_t id = LD32(slot), gp = LD32(slot + 4); uint8_t sp[SLOTPARAM_LEN];
        if (gp) memcpy(sp, MEM + gp, SLOTPARAM_LEN); else if (!slot_read(id, sp)) RET(0);
        time_t now = time(NULL); struct tm m; localtime_r(&now, &m);
        /* modifiedTime (SceDateTime) setelah status, title[64B], subTitle[128B], detail[512B], iconPath[64], userParam, sizeKB */
        const uint16_t dt[6] = { (uint16_t)(m.tm_year + 1900), (uint16_t)(m.tm_mon + 1), (uint16_t)m.tm_mday, (uint16_t)m.tm_hour, (uint16_t)m.tm_min, (uint16_t)m.tm_sec };
        memcpy(sp + 0x30C, dt, 12); memset(sp + 0x318, 0, 4);
        if (!slot_write(id, sp)) RET(APPUTIL_ERR_NO_SPACE);
    }
    RET(0);
}
void hlen_sceAppUtilSaveDataDataRemove(CPU *c) {  /* (slot*, files*, num, mount*); item 0x2C {path, mode} */
    uint32_t slot = c->r[0], files = c->r[1], num = c->r[2];
    if (slot && LD32(slot) >= SLOT_MAX) RET(APPUTIL_ERR_PARAM);
    for (uint32_t i = 0; i < num; i++) {
        uint32_t it = files + 0x2C * i; char p[1024];
        if (!LD32(it) || !save_path(GSTR(LD32(it)), p, sizeof p)) RET(APPUTIL_ERR_PARAM);
        if (unlink(p) && rmdir(p) && errno != ENOENT) fprintf(stderr, "[save] gagal hapus %s\n", p);
    }
    if (slot && num && LD32(files + 4) == 0) { char p[1024]; slot_file(LD32(slot), p, sizeof p); unlink(p); }
    RET(0);
}
void hlen_sceAppUtilSaveDataSlotGetParam(CPU *c) {  /* (id, param*, mount*) */
    uint8_t sp[SLOTPARAM_LEN];
    if (c->r[0] >= SLOT_MAX || !c->r[1]) RET(APPUTIL_ERR_PARAM);
    if (!slot_read(c->r[0], sp)) RET(APPUTIL_ERR_NO_SLOT);
    memset(sp, 0, 4); memcpy(MEM + c->r[1], sp, SLOTPARAM_LEN); RET(0);
}
/* cond {type, from, range, ...}; result {hitNum, slotList*}; slot 0x10 {id, status, userParam, emptyParam*}; work {buf*, size} */
void hlen_sceAppUtilSaveDataSlotSearch(CPU *c) {
    uint32_t work = c->r[0], cond = c->r[1], res = c->r[2];
    if (!cond || !res) RET(APPUTIL_ERR_PARAM);
    if (work) ST32(res + 4, LD32(work));
    uint32_t type = LD32(cond), from = LD32(cond + 4), range = LD32(cond + 8), list = LD32(res + 4), hit = 0;
    uint64_t end = (uint64_t)from + range; if (end > SLOT_MAX) end = SLOT_MAX;
    for (uint32_t i = from; i < end; i++) {
        uint8_t sp[SLOTPARAM_LEN]; int exist = slot_read(i, sp);
        if ((type == 0) != (exist != 0)) continue;                      /* 0 = slot ada, 1 = slot kosong */
        if (list) {
            uint32_t e = list + 0x10 * hit, st = 0, up = 0;
            if (exist) { memcpy(&st, sp, 4); memcpy(&up, sp + 0x304, 4); }
            ST32(e, i); ST32(e + 4, st); ST32(e + 8, up); ST32(e + 12, 0);
        }
        hit++;
    }
    ST32(res, hit); RET(0);
}
OK(sceAppUtilSaveDataMount) OK(sceAppUtilSaveDataUmount)
/* DLC: game memeriksa setiap ID lewat sceAppUtilDrmOpen. Seperti Vita3K, sebuah ID hanya "terpasang" bila foldernya
   ada di addcont0:. Isi folder addcont dicatat sekali agar salah letak terlihat di log. */
static void addcont_list_once(void) {
    static int done;
    if (done) return;
    done = 1;
    char root[1024]; hle_map_path("addcont0:", root, sizeof root);
    DIR *d = opendir(root);
    if (!d) { fprintf(stderr, "[dlc] folder %s tidak bisa dibuka (errno %d)\n", root, errno); return; }
    unsigned count = 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        if (e->d_name[0] == '.') continue;
        if (count++ < 40) fprintf(stderr, "[dlc] isi folder addcont: %s\n", e->d_name);
    }
    closedir(d);
    fprintf(stderr, "[dlc] %u entri di %s\n", count, root);
}
static int addcont_exists(uint32_t id, char name[17]) {   /* SceAppUtilDrmAddcontId { char data[17] } */
    memcpy(name, MEM + id, 16); name[16] = 0;
    if (!name[0] || name[0] == '.' || strchr(name, '/')) return 0;
    char guest[32], host[1024]; snprintf(guest, sizeof guest, "addcont0:%s", name);
    hle_map_path(guest, host, sizeof host);
    struct stat st;
    return stat(host, &st) == 0 && S_ISDIR(st.st_mode);
}
void hlen_sceAppUtilDrmOpen(CPU *c) {
    if (!c->r[0]) RET(APPUTIL_ERR_PARAM);
    addcont_list_once();
    char name[17];
    const int found = addcont_exists(c->r[0], name);
    static unsigned shown_found, shown_missing;   /* game memeriksa berulang: batasi catatan */
    if (found ? shown_found < 200 : shown_missing < 10) {
        if (found) shown_found++; else shown_missing++;
        fprintf(stderr, "[dlc] cek %s: %s\n", name, found ? "ada" : "tidak ada");
    }
    RET(found ? 0u : 0x80010002u);   /* SCE_ERROR_ERRNO_ENOENT */
}
void hlen_sceAppUtilDrmClose(CPU *c) {
    if (!c->r[0]) RET(APPUTIL_ERR_PARAM);
    char name[17];
    RET(addcont_exists(c->r[0], name) ? 0u : 0x80100604u);   /* SCE_APPUTIL_ERROR_NOT_MOUNTED */
}
/* tanpa DLC unduhan latar, toko, dan event aplikasi */
void hlen_sceAppUtilBgdlGetStatus(CPU *c) { if (c->r[0]) memset(MEM + c->r[0], 0, 4); RET(0); }
void hlen_sceAppUtilStoreBrowse(CPU *c) { RET(APPUTIL_ERR_PARAM); }
void hlen_sceAppUtilAppEventParseGameCustomData(CPU *c) { RET(APPUTIL_ERR_PARAM); }
void hlen_sceAppUtilAppEventParseNpAppDataMessage(CPU *c) { RET(APPUTIL_ERR_PARAM); }
void hlen_sceAppUtilAppEventParseNpInviteMessage(CPU *c) { RET(APPUTIL_ERR_PARAM); }

/* ---- SceAppMgr / ScreenShot */
OK(sceAppMgrAcquireBgmPort) OK(sceAppMgrReleaseBgmPort) OK(sceAppMgrSetNetworkDisconnectionWarningDialogState)
OK(sceScreenShotEnable) OK(sceScreenShotDisable) OK(sceScreenShotSetParam) OK(sceScreenShotSetOverlayImage)
void hlen_sceAppMgrReceiveSystemEvent(CPU *c) { if (c->r[0]) memset(MEM + c->r[0], 0, 0x40); RET(0); }   /* tidak ada event */
void hlen__sceAppMgrGetAppState(CPU *c) { if (c->r[0] && c->r[1] <= 0x100) memset(MEM + c->r[0], 0, c->r[1]); RET(0); }

void hlen_sceIoWrite(CPU *c) {     /* (fd, buf, size); 0x20001/0x20002 = stdout/stderr dari sceKernelGetStd* */
    if (c->r[0] == 0x20001 || c->r[0] == 0x20002) {
        /* stderr tak berpenyangga: fwrite langsung dari memori guest menjadi IPC dengan halaman guest terkunci (thread guest lain yang
           menulis halaman itu bisa crash) dan teks yang berubah di tengah tulis merusak log. Lewat buffer host. */
        fflush(stderr);
        const ssize_t n = guest_write(fileno(stderr), MEM + c->r[1], c->r[2]);
        RET(n < 0 ? c->r[2] : (uint32_t)n);
    }
    int fd = hle_host_fd(c->r[0]); if (fd < 0) RET(0x80010000u | EBADF);
    ssize_t n = guest_write(fd, MEM + c->r[1], c->r[2]); RET(n < 0 ? 0x80010000u | (uint32_t)errno : (uint32_t)n);
}

/* ---- CommonDialog */
OK(sceCommonDialogUpdate)
static void log_text(const char *what, uint32_t g) { if (tracing() && g) fprintf(stderr, "[dialog] %s: %.200s\n", what, GSTR(g)); }

/* pesan: param = sdkVersion, commonParam (76 B), mode @80, userMsg @84, sysMsg @88, errCode @92, progBar @96 */
static struct { uint32_t status, mode, button; } msg;
void hlen_sceMsgDialogInit(CPU *c) {
    uint32_t p = c->r[0]; if (!p) RET(DLG_ERR_NULL); if (msg.status) RET(DLG_ERR_BUSY);
    msg.mode = LD32(p + 80); msg.status = ST_FINISHED; msg.button = BTN_YES;
    if (msg.mode == 1 && LD32(p + 84)) {              /* USER_MSG {buttonType, msg*} */
        uint32_t u = LD32(p + 84), bt = LD32(u); log_text("pesan", LD32(u + 4));
        if (bt == 2) { msg.status = ST_RUNNING; msg.button = BTN_INVALID; }   /* tanpa tombol: menunggu Close */
    } else if (msg.mode == 4) { msg.status = ST_RUNNING; msg.button = BTN_INVALID; }   /* progress bar */
    RET(0);
}
void hlen_sceMsgDialogGetStatus(CPU *c) { RET(msg.status); }
void hlen_sceMsgDialogClose(CPU *c) { if (!msg.status) RET(DLG_ERR_NOT_IN_USE); msg.status = ST_FINISHED; RET(0); }
void hlen_sceMsgDialogAbort(CPU *c) { hlen_sceMsgDialogClose(c); }
void hlen_sceMsgDialogGetResult(CPU *c) {        /* {mode, result, buttonId} */
    if (msg.status != ST_FINISHED) RET(DLG_ERR_NOT_FINISHED); if (!c->r[0]) RET(DLG_ERR_NULL);
    ST32(c->r[0], msg.mode); ST32(c->r[0] + 4, 0); ST32(c->r[0] + 8, msg.button); RET(0);
}
void hlen_sceMsgDialogTerm(CPU *c) { if (!msg.status) RET(DLG_ERR_NOT_IN_USE); msg.status = ST_NONE; RET(0); }

/* keyboard: title @40, maxTextLength @44, initialText @48, inputTextBuffer @52 (UTF-16) */
static uint32_t ime_status, ime_button;
#ifdef __SWITCH__
int switch_keyboard(const uint16_t *title, const uint16_t *initial, uint16_t *out, uint32_t max);   /* switch_ime.c */
#endif
void hlen_sceImeDialogInit(CPU *c) {
    uint32_t p = c->r[0]; if (!p) RET(DLG_ERR_NULL); if (ime_status) RET(DLG_ERR_BUSY);
    uint32_t title = LD32(p + 40), max = LD32(p + 44), init = LD32(p + 48), out = LD32(p + 52);
    uint16_t t[65] = {0}, in[513] = {0}, res[513] = {0}; uint32_t n = 0;
    if (max > 512) max = 512;
    if (title) for (uint32_t i = 0; i < 64 && LD16(title + 2 * i); i++) t[i] = LD16(title + 2 * i);
    if (init) while (n < max && LD16(init + 2 * n)) { in[n] = LD16(init + 2 * n); n++; }
    ime_button = 2;                                    /* ENTER */
#ifdef __SWITCH__
    if (out && max) {
        if (!switch_keyboard(t, in, res, max)) { ime_button = 1; memcpy(res, in, sizeof res); }   /* CLOSE */
    }
#else
    memcpy(res, in, sizeof res);
#endif
    if (out) { for (n = 0; n < max && res[n]; n++) ST16(out + 2 * n, res[n]); ST16(out + 2 * n, 0); }
    ime_status = ST_FINISHED; RET(0);
}
void hlen_sceImeDialogGetStatus(CPU *c) { RET(ime_status); }
void hlen_sceImeDialogAbort(CPU *c) { if (!ime_status) RET(DLG_ERR_NOT_IN_USE); ime_status = ST_FINISHED; RET(0); }
void hlen_sceImeDialogGetResult(CPU *c) {        /* {result, button}: 1 = CLOSE, 2 = ENTER */
    if (ime_status != ST_FINISHED) RET(DLG_ERR_NOT_FINISHED); if (!c->r[0]) RET(DLG_ERR_NULL);
    ST32(c->r[0], 0); ST32(c->r[0] + 4, ime_button); RET(0);
}
void hlen_sceImeDialogTerm(CPU *c) { if (!ime_status) RET(DLG_ERR_NOT_IN_USE); ime_status = ST_NONE; RET(0); }

/* save data dialog.
   param: mode @80, dispType @84 (1 save, 2 load, 3 delete), fixed @88, list @92, userMsg @96, sysMsg @100,
   errorCode @104, progress @108, userdata @120. targetSlot = {id, status, userParam, emptyParam*}. */
static struct { uint32_t status, sub, mode, disp, result, button, slot, userdata, param_buf; } sd;
/* isi mode/dispType/target dari param; dipakai Init dan Continue */
static uint32_t sd_setup(uint32_t p) {
    uint32_t mode = LD32(p + 80), disp = LD32(p + 84);
    sd.mode = mode; if (disp) sd.disp = disp;
    sd.result = 0; sd.button = BTN_INVALID; sd.sub = ST_FINISHED;
    uint32_t answer = sd.disp == 3 ? BTN_NO : BTN_YES;
    switch (mode) {
    case 1: if (LD32(p + 88)) sd.slot = LD32(LD32(p + 88)); sd.button = BTN_YES; break;                 /* FIXED */
    case 2: {                                                                                         /* LIST {slotList*, size, focusPos, focusId} */
        uint32_t l = LD32(p + 92); if (!l) return DLG_ERR_NULL;
        uint32_t arr = LD32(l), n = LD32(l + 4), found = 0; uint8_t tmp[SLOTPARAM_LEN];
        for (uint32_t i = 0; i < n && i < SLOT_MAX && !found; i++) {
            uint32_t id = LD32(arr + 0x10 * i); if (id >= SLOT_MAX) continue;
            if (sd.disp == 1 || slot_read(id, tmp)) { sd.slot = id; found = 1; }
        }
        if (LD32(l + 8) == 8 && LD32(l + 12) < SLOT_MAX && (sd.disp == 1 || slot_read(LD32(l + 12), tmp))) { sd.slot = LD32(l + 12); found = 1; }
        if (found && sd.disp != 3) sd.button = BTN_YES; else sd.result = 1;                             /* USER_CANCELED */
        break; }
    case 3: {                                                                                         /* USER_MSG {buttonType, msg*, targetSlot} */
        uint32_t u = LD32(p + 96); if (!u) return DLG_ERR_NULL;
        log_text("save", LD32(u + 4)); sd.slot = LD32(u + 8);
        if (LD32(u) == 2) sd.sub = ST_RUNNING; else sd.button = LD32(u) == 1 ? answer : BTN_YES;
        break; }
    case 4: {                                                                                         /* SYSTEM_MSG {type, value, targetSlot} */
        uint32_t s = LD32(p + 100); if (!s) return DLG_ERR_NULL;
        sd.slot = LD32(s + 8); sd.button = answer;
        if (tracing()) fprintf(stderr, "[dialog] save sysMsg %u -> tombol %u\n", LD32(s), sd.button);
        break; }
    case 5: { uint32_t e = LD32(p + 104); if (e) { sd.slot = LD32(e + 4); fprintf(stderr, "[dialog] save kode error 0x%08X\n", LD32(e)); } sd.button = BTN_YES; break; }
    case 6: { uint32_t g = LD32(p + 108); if (g) sd.slot = LD32(g + 64); sd.sub = ST_RUNNING; break; }  /* PROGRESS: menunggu SubClose/Finish */
    default: return DLG_ERR_NOT_SUPPORTED;
    }
    return 0;
}
void hlen_sceSaveDataDialogInit(CPU *c) {
    uint32_t p = c->r[0]; if (!p) RET(DLG_ERR_NULL); if (sd.status) RET(DLG_ERR_BUSY);
    sd.disp = 0; sd.slot = 0; sd.userdata = LD32(p + 120);
    uint32_t e = sd_setup(p); if (e) RET(e);
    sd.status = ST_RUNNING; RET(0);
}
void hlen_sceSaveDataDialogContinue(CPU *c) {
    uint32_t p = c->r[0]; if (!p) RET(DLG_ERR_NULL); if (sd.status != ST_RUNNING) RET(DLG_ERR_NOT_RUNNING);
    uint32_t keep = sd.slot, e = sd_setup(p);
    if (!e && (sd.mode == 6) && !LD32(p + 108)) sd.slot = keep;
    RET(e);
}
void hlen_sceSaveDataDialogGetStatus(CPU *c) { RET(sd.status); }
void hlen_sceSaveDataDialogGetSubStatus(CPU *c) { RET(sd.status == ST_RUNNING ? sd.sub : ST_NONE); }
void hlen_sceSaveDataDialogSubClose(CPU *c) { if (sd.status != ST_RUNNING || sd.sub != ST_RUNNING) RET(DLG_ERR_NOT_RUNNING); sd.sub = ST_FINISHED; sd.result = 0; RET(0); }
OK(sceSaveDataDialogProgressBarSetValue)
void hlen_sceSaveDataDialogFinish(CPU *c) { if (sd.status != ST_RUNNING) RET(DLG_ERR_NOT_RUNNING); sd.status = ST_FINISHED; RET(0); }
void hlen_sceSaveDataDialogAbort(CPU *c) { if (!sd.status) RET(DLG_ERR_NOT_IN_USE); sd.status = ST_FINISHED; sd.result = 2; RET(0); }
void hlen_sceSaveDataDialogGetResult(CPU *c) {   /* {mode, result, buttonId, slotId, slotInfo* @16, userdata @20}; slotInfo {isExist, slotParam*} */
    uint32_t r = c->r[0]; if (!r) RET(DLG_ERR_NULL);
    if (!sd.status || (sd.status != ST_FINISHED && sd.sub != ST_FINISHED)) RET(DLG_ERR_NOT_FINISHED);
    ST32(r, sd.mode); ST32(r + 4, sd.result); ST32(r + 8, sd.button); ST32(r + 12, sd.slot); ST32(r + 20, sd.userdata);
    uint32_t info = LD32(r + 16);
    if (info) {
        uint8_t tmp[SLOTPARAM_LEN]; int exist = sd.slot < SLOT_MAX && slot_read(sd.slot, tmp);
        if (!sd.param_buf) sd.param_buf = gheap_malloc(&g_heap, SLOTPARAM_LEN);
        if (sd.param_buf) { if (exist) memcpy(MEM + sd.param_buf, tmp, SLOTPARAM_LEN); else memset(MEM + sd.param_buf, 0, SLOTPARAM_LEN); }
        ST32(info, (uint32_t)exist); ST32(info + 4, sd.param_buf);
    }
    RET(0);
}
void hlen_sceSaveDataDialogTerm(CPU *c) { if (!sd.status) RET(DLG_ERR_NOT_IN_USE); sd.status = ST_NONE; RET(0); }

/* toko, undangan, data kustom: tidak tersedia */
#define NODLG(n) void hlen_##n##Init(CPU *c) { c->r[0] = DLG_ERR_NOT_SUPPORTED; } void hlen_##n##GetStatus(CPU *c) { c->r[0] = 0; } \
    void hlen_##n##GetResult(CPU *c) { c->r[0] = DLG_ERR_NOT_IN_USE; } void hlen_##n##Term(CPU *c) { c->r[0] = DLG_ERR_NOT_IN_USE; }
NODLG(sceStoreCheckoutDialog) NODLG(sceInvitationDialog) NODLG(sceGameCustomDataDialog)
