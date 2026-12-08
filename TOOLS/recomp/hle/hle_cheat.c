/* hle_cheat.c — cheat unlimited_money, unlock_all_mitama, max_mitama_skill, no_craft_material, dan unlock_all_equipment
   (config.ini, bawaan false). Cheat save hanya hidup di memori sampai pemain menyimpan game (lihat hle_cheat_overlay).
   Money ada di dua tempat dalam save Toukiden 2: ringkasan (0x6F) dan data pemain (0x41EEB), u32 little-endian,
   tidak sejajar. Empat byte terakhir berkas = jumlah semua byte sebelumnya. Nilai diisi setiap kali save dimuat,
   bukan dikunci saat bermain. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "recomp_cpu.h"
#include "hle_util.h"

#define SAVE_SIZE 497875u
static const uint32_t money_at[2] = { 0x6F, 0x41EEB };

static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* play00_user.bin, play02_safe.bin, ... → nomor 0-99 * 4 + jenis; -1 bila bukan berkas save */
static int save_key(const char *path) {
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    if (strlen(name) != 15 || strncmp(name, "play", 4) || name[6] != '_') return -1;
    if (name[4] < '0' || name[4] > '9' || name[5] < '0' || name[5] > '9') return -1;
    static const char *const kind[4] = { "user.bin", "btle.bin", "chkp.bin", "safe.bin" };
    for (int k = 0; k < 4; k++)
        if (!strcmp(name + 7, kind[k])) return ((name[4] - '0') * 10 + (name[5] - '0')) * 4 + k;
    return -1;
}

/* unlock_all_mitama / max_mitama_skill: 250 catatan Mitama @0x51A91, 49 byte per catatan, nomor = urutan tabel nama
   Mitama (70 = Yoshitsune, dicocokkan dengan save). Hanya nomor 0-199 (209-226 kolaborasi/tambahan dibiarkan). */
#define MITAMA_AT 0x51A91u
#define MITAMA_SIZE 49u
#define MITAMA_COUNT 200u
#define MITAMA_HEAD 13u   /* byte pertama tiap catatan yang bisa diubah cheat */
static const uint8_t mitama_empty[MITAMA_HEAD] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF };
static const uint8_t mitama_new[MITAMA_HEAD]   = { 1, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0,    0xFF, 0xFF };

static unsigned unlock_mitama(uint8_t *data) {
    unsigned added = 0;
    for (unsigned k = 0; k < MITAMA_COUNT; k++) {
        uint8_t *record = data + MITAMA_AT + k * MITAMA_SIZE;
        if (memcmp(record, mitama_empty, MITAMA_HEAD)) continue;
        memcpy(record, mitama_new, MITAMA_HEAD);
        added++;
    }
    return added;
}

/* Mitama yang dimiliki (byte 0 dan byte 9 terisi): byte 0 (tingkat, 1-3) dan byte 1-8 (level skill, 0-3) semuanya jadi 3.
   Mitama yang sudah maksimal di save (mis. Nene, Iyo) memakai kesembilan byte itu, jadi 0 dianggap belum dipelajari. */
static unsigned max_mitama_skill(uint8_t *data) {
    unsigned changed = 0;
    for (unsigned k = 0; k < MITAMA_COUNT; k++) {
        uint8_t *record = data + MITAMA_AT + k * MITAMA_SIZE;
        if (!record[0] || !record[9]) continue;
        unsigned before = changed;
        for (unsigned j = 0; j < 9; j++)
            if (record[j] != 3) { record[j] = 3; changed = before + 1; }
    }
    return changed;
}

static uint32_t byte_sum(const uint8_t *data) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < SAVE_SIZE - 4; i++) sum += data[i];
    return sum;
}

/* Berkas save di SD tidak diubah dan tidak ada berkas sementara. Isi yang sudah dicurangi dibuat di memori (hle_cheat_overlay),
   lalu tiap pembacaan berkas itu oleh game ditimpa dengan isi tersebut (hle_cheat_patch), jadi cheat hanya ada di memori game.
   Bila pemain menyimpan lewat menu game, isi memori (termasuk cheat) ikut tertulis; bila tidak menyimpan, save di SD tetap
   seperti semula. */
/* isi save yang sudah dicurangi (SAVE_SIZE byte, harus di-free) bila berkas ini save yang valid dan ada cheat save aktif; NULL = tidak ada */
uint8_t *hle_cheat_overlay(const char *path) {
    const char *money_setting = getenv("SENRAN_CHEAT_MONEY");
    const char *mitama_setting = getenv("SENRAN_CHEAT_MITAMA");
    const char *skill_setting = getenv("SENRAN_CHEAT_MITAMASKILL");
    const int want_money = money_setting && *money_setting;
    const int want_mitama = mitama_setting && *mitama_setting == '1';
    const int want_skill = skill_setting && *skill_setting == '1';
    if ((!want_money && !want_mitama && !want_skill) || save_key(path) < 0) return NULL;
    struct stat st;
    if (stat(path, &st) || st.st_size != SAVE_SIZE) return NULL;
    uint8_t *data = malloc(SAVE_SIZE);
    if (!data) return NULL;
    FILE *f = fopen(path, "rb");
    const int loaded = f && fread(data, 1, SAVE_SIZE, f) == SAVE_SIZE;
    if (f) fclose(f);
    /* hanya berkas utuh: slot terisi (nama di 0x10), checksum cocok, dan kedua salinan money sama */
    if (!loaded || !data[0x10] || byte_sum(data) != get32(data + SAVE_SIZE - 4) || get32(data + money_at[0]) != get32(data + money_at[1])) {
        if (loaded && data[0x10]) fprintf(stderr, "[cheat] %s tidak dikenali, save tidak dicurangi\n", path);
        free(data);
        return NULL;
    }
    const uint32_t before = get32(data + money_at[0]);
    const uint32_t money = want_money ? (uint32_t)strtoul(money_setting, NULL, 10) : before;
    const unsigned mitama = want_mitama ? unlock_mitama(data) : 0;
    const unsigned skill = want_skill ? max_mitama_skill(data) : 0;
    if (money == before && !mitama && !skill) { free(data); return NULL; }
    for (int k = 0; k < 2; k++) put32(data + money_at[k], money);
    put32(data + SAVE_SIZE - 4, byte_sum(data));
    if (money != before) fprintf(stderr, "[cheat] money %u -> %u (hanya di memori) untuk %s\n", before, money, path);
    if (mitama) fprintf(stderr, "[cheat] %u Mitama dibuka (hanya di memori) untuk %s\n", mitama, path);
    if (skill) fprintf(stderr, "[cheat] skill %u Mitama dimaksimalkan (hanya di memori) untuk %s\n", skill, path);
    return data;
}

/* menimpa `n` byte hasil baca di `dst` (posisi berkas `off`) dengan isi yang sudah dicurangi */
void hle_cheat_patch(const uint8_t *overlay, uint64_t off, uint8_t *dst, size_t n) {
    if (!overlay || off >= SAVE_SIZE) return;
    if (n > SAVE_SIZE - off) n = (size_t)(SAVE_SIZE - off);
    memcpy(dst, overlay + off, n);
}

/* Cheat blacksmith: fungsi inventaris diberi kait di awal (armrecomp.py --hook). Jawabannya diubah hanya bila
   pemanggilnya fungsi blacksmith (c->r[14] = alamat kembali), jadi bagian lain game tetap menghitung dan memakai
   item seperti biasa. Save tidak diubah. Rentang = batas fungsi pemanggil di eboot PCSE00940. */
static const uint32_t craft_code[][2] = {    /* no_craft_material */
    { 0x8116BF92, 0x8116CE50 },  /* empat pemeriksaan "bisa dibuat?" (berurutan) */
    { 0x812EC49E, 0x812EC87C },  /* dialog bahan pengganti */
    { 0x812ED002, 0x812ED622 },  /* pelaksanaan: material dipotong di sini */
    { 0x812F1B04, 0x812F1EE2 },
    { 0x812F2954, 0x812F2F4E },
    { 0x812FB808, 0x812FBC7C },
    { 0x812FCB78, 0x812FD000 },
};
/* unlock_all_equipment: daftar blacksmith menyembunyikan equipment yang material kuncinya belum pernah didapat */
static const uint32_t list_code[][2] = { { 0x81256418, 0x8125C000 } };

static int called_from(const CPU *c, const uint32_t (*range)[2], unsigned count) {
    const uint32_t from = c->r[14] & ~1u;
    for (unsigned i = 0; i < count; i++)
        if (from > range[i][0] && from <= range[i][1]) return 1;
    return 0;
}

static int enabled(const char *name, const char *label) {
    const char *setting = getenv(name);
    if (!setting || *setting != '1') return 0;
    fprintf(stderr, "[cheat] %s aktif\n", label);
    return 1;
}

/* pengukuran pembatas frame game: fn_8145250C(timer*, vblank) dipanggil sekali per frame (loop fn_81208B90).
   Hanya mencatat; fungsi aslinya tetap jalan. Tiap 300 frame ke stderr: batas (vblank), sisa waktu yang sudah lewat
   saat masuk (vblank), berapa kali tidak perlu menunggu, dan jarak antar-panggilan (= periode frame game). */
static void limiter_note(CPU *c) {
    static uint64_t last_ns, n, no_wait, per_ns, per_n, ent_sum, need_hist[8];
    static double max_per;
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    const uint64_t now_ns = (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
    const uint32_t need = c->r[1], start = LD32(c->r[0]);
    const uint32_t now = (uint32_t)(t.tv_sec * 60 + t.tv_nsec / 16683350);
    const uint32_t elapsed = now - start;
    if (last_ns) { const uint64_t d = now_ns - last_ns; if (d < 1000000000ull) { per_ns += d; per_n++; if ((double)d > max_per) max_per = (double)d; } }
    last_ns = now_ns;
    need_hist[need < 7 ? need : 7]++;
    ent_sum += elapsed < 1000 ? elapsed : 0;
    if (elapsed >= need) no_wait++;
    if (++n % 300 == 0) {
        fprintf(stderr, "[batas-frame] 300 panggilan: batas(vblank) n0=%llu n1=%llu n2=%llu n3=%llu n4+=%llu | sudah-lewat-saat-masuk=%.2f vblank | tanpa-tunggu=%llu | periode=%.1f ms (maks %.0f)\n",
                (unsigned long long)need_hist[0], (unsigned long long)need_hist[1], (unsigned long long)need_hist[2], (unsigned long long)need_hist[3],
                (unsigned long long)(need_hist[4] + need_hist[5] + need_hist[6] + need_hist[7]), (double)ent_sum / 300.0, (unsigned long long)no_wait,
                per_n ? (double)per_ns / 1e6 / (double)per_n : 0.0, max_per / 1e6);
        memset(need_hist, 0, sizeof need_hist); ent_sum = 0; no_wait = 0; per_ns = 0; per_n = 0; max_per = 0;
    }
}

int hle_cheat_hook(CPU *c, uint32_t fn) {
    if (fn == 0x8145250C) { limiter_note(c); return 0; }
    static int no_material = -1, unlock_all = -1;
    if (no_material < 0) {
        unlock_all = enabled("SENRAN_CHEAT_UNLOCK", "unlock_all_equipment");
        no_material = enabled("SENRAN_CHEAT_NOMATERIAL", "no_craft_material");
    }
    if (fn == 0x811529EE) {  /* material pernah didapat? */
        if (!unlock_all || !called_from(c, list_code, sizeof list_code / sizeof list_code[0])) return 0;
        c->r[0] = 1;
        return 1;
    }
    if (!no_material || !called_from(c, craft_code, sizeof craft_code / sizeof craft_code[0])) return 0;
    switch (fn) {
    case 0x811526F6: c->r[0] = 1; return 1;  /* punya cukup bahan? ya */
    case 0x81152786: c->r[0] = 0; return 1;  /* kekurangan bahan: 0 */
    case 0x811522BE: return 1;               /* buang bahan: dilewati */
    default: return 0;
    }
}
