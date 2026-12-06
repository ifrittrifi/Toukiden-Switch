/* hle_cheat.c — cheat unlimited_money, unlock_all_mitama, max_mitama_skill, no_craft_material, dan unlock_all_equipment
   (config.ini, bawaan false). Cheat save hanya hidup di memori: berkas save di SD tidak diubah (lihat hle_cheat_path).
   Zeni ada di dua tempat dalam save Toukiden 2: ringkasan (0x6F) dan data pemain (0x41EEB), u32 little-endian,
   tidak sejajar. Empat byte terakhir berkas = jumlah semua byte sebelumnya. Nilai diisi setiap kali save dimuat,
   bukan dikunci saat bermain. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include "recomp_cpu.h"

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

/* byte 0 (tingkat, 1-3) dan byte 1-8 (level skill, 0-3) Mitama yang dimiliki naik ke 3; skill yang masih 0 dibiarkan */
static unsigned max_mitama_skill(uint8_t *data) {
    unsigned changed = 0;
    for (unsigned k = 0; k < MITAMA_COUNT; k++) {
        uint8_t *record = data + MITAMA_AT + k * MITAMA_SIZE;
        if (!record[0] || !record[9]) continue;
        unsigned before = changed;
        for (unsigned j = 0; j < 9; j++)
            if (record[j] && record[j] < 3) { record[j] = 3; changed = before + 1; }
    }
    return changed;
}

static uint32_t byte_sum(const uint8_t *data) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < SAVE_SIZE - 4; i++) sum += data[i];
    return sum;
}

/* Save di SD tidak pernah diubah oleh cheat. Saat game membuka save untuk dibaca, isi yang sudah dicurangi ditulis ke
   berkas sementara dan jalur dialihkan ke sana. Saat game menyimpan, nilai cheat yang belum diubah game dikembalikan ke
   nilai aslinya (hle_cheat_undo), jadi save hanya berisi kemajuan nyata. */
typedef struct {
    int money_cheated;
    uint32_t money_orig, money_cheat;
    uint8_t rec_orig[MITAMA_COUNT][MITAMA_HEAD], rec_cheat[MITAMA_COUNT][MITAMA_HEAD];
} CheatState;
static CheatState *states[400];

static void temp_name(const char *path, char *out, size_t cap) {
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    size_t dir = slash ? (size_t)(slash - path) : 0;
    while (dir && path[dir - 1] == '/') dir--;
    size_t parent = dir;                                  /* satu tingkat di atas folder save */
    while (parent && path[parent - 1] != '/') parent--;
    while (parent && path[parent - 1] == '/') parent--;
    snprintf(out, cap, "%.*s/cheat_tmp/%s", (int)(parent ? parent : dir), path, name);
}

/* mengisi `out` dengan jalur berkas sementara bila save ini dicurangi; 0 = pakai berkas asli */
int hle_cheat_path(const char *path_in, char *out, size_t cap) {
    char path[1024];
    snprintf(path, sizeof path, "%s", path_in);
    const char *money_setting = getenv("SENRAN_CHEAT_MONEY");
    const char *mitama_setting = getenv("SENRAN_CHEAT_MITAMA");
    const char *skill_setting = getenv("SENRAN_CHEAT_MITAMASKILL");
    const int want_money = money_setting && *money_setting;
    const int want_mitama = mitama_setting && *mitama_setting == '1';
    const int want_skill = skill_setting && *skill_setting == '1';
    const int key = save_key(path);
    if ((!want_money && !want_mitama && !want_skill) || key < 0) return 0;
    struct stat st;
    if (stat(path, &st) || st.st_size != SAVE_SIZE) return 0;
    uint8_t *data = malloc(SAVE_SIZE);
    if (!data) return 0;
    FILE *f = fopen(path, "rb");
    const int loaded = f && fread(data, 1, SAVE_SIZE, f) == SAVE_SIZE;
    if (f) fclose(f);
    /* hanya berkas utuh: slot terisi (nama di 0x10), checksum cocok, dan kedua salinan zeni sama */
    if (!loaded || !data[0x10] || byte_sum(data) != get32(data + SAVE_SIZE - 4) || get32(data + money_at[0]) != get32(data + money_at[1])) {
        if (loaded && data[0x10]) fprintf(stderr, "[cheat] %s tidak dikenali, save tidak dicurangi\n", path);
        free(data);
        return 0;
    }
    if (!states[key]) states[key] = malloc(sizeof(CheatState));
    CheatState *s = states[key];
    if (!s) { free(data); return 0; }
    s->money_orig = get32(data + money_at[0]);
    for (unsigned k = 0; k < MITAMA_COUNT; k++) memcpy(s->rec_orig[k], data + MITAMA_AT + k * MITAMA_SIZE, MITAMA_HEAD);
    const uint32_t money = want_money ? (uint32_t)strtoul(money_setting, NULL, 10) : s->money_orig;
    const unsigned mitama = want_mitama ? unlock_mitama(data) : 0;
    const unsigned skill = want_skill ? max_mitama_skill(data) : 0;
    s->money_cheated = money != s->money_orig;
    s->money_cheat = money;
    for (unsigned k = 0; k < MITAMA_COUNT; k++) memcpy(s->rec_cheat[k], data + MITAMA_AT + k * MITAMA_SIZE, MITAMA_HEAD);
    int ok = 0;
    if (s->money_cheated || mitama || skill) {
        for (int k = 0; k < 2; k++) put32(data + money_at[k], money);
        put32(data + SAVE_SIZE - 4, byte_sum(data));
        temp_name(path, out, cap);
        char dir[1100]; snprintf(dir, sizeof dir, "%s", out);
        *strrchr(dir, '/') = 0;
        mkdir(dir, 0777);
        FILE *t = fopen(out, "wb");
        ok = t && fwrite(data, 1, SAVE_SIZE, t) == SAVE_SIZE;
        if (t && fclose(t)) ok = 0;
        if (ok) {
            if (s->money_cheated) fprintf(stderr, "[cheat] zeni %u -> %u (hanya di memori) untuk %s\n", s->money_orig, money, path);
            if (mitama) fprintf(stderr, "[cheat] %u Mitama dibuka (hanya di memori) untuk %s\n", mitama, path);
            if (skill) fprintf(stderr, "[cheat] skill %u Mitama dimaksimalkan (hanya di memori) untuk %s\n", skill, path);
        } else fprintf(stderr, "[cheat] gagal membuat berkas sementara %s, cheat save tidak aktif\n", out);
    }
    free(data);
    return ok;
}

/* dipanggil sebelum game menulis save: mengembalikan nilai cheat yang belum diubah game */
void hle_cheat_undo(const char *path, uint8_t *snap, uint32_t size, uint64_t offset) {
    const int key = save_key(path);
    if (key < 0 || !states[key] || size != SAVE_SIZE || offset != 0 || !snap[0x10]) return;
    const CheatState *s = states[key];
    int changed = 0;
    const uint32_t now = get32(snap + money_at[0]);
    if (s->money_cheated && now == get32(snap + money_at[1])) {
        const uint32_t value = s->money_orig + (now - s->money_cheat);   /* selisih akibat belanja/hadiah ikut tersimpan */
        for (int k = 0; k < 2; k++) put32(snap + money_at[k], value);
        changed = 1;
    }
    for (unsigned k = 0; k < MITAMA_COUNT; k++) {
        uint8_t *record = snap + MITAMA_AT + k * MITAMA_SIZE;
        if (!memcmp(record, s->rec_cheat[k], MITAMA_HEAD) && memcmp(record, s->rec_orig[k], MITAMA_HEAD)) {
            memcpy(record, s->rec_orig[k], MITAMA_HEAD);
            changed = 1;
        }
    }
    if (changed) put32(snap + SAVE_SIZE - 4, byte_sum(snap));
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

int hle_cheat_hook(CPU *c, uint32_t fn) {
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
