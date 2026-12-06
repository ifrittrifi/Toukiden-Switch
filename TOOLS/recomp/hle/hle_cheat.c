/* hle_cheat.c — cheat unlimited_money, unlock_all_mitama, no_craft_material, dan unlock_all_equipment (config.ini, bawaan false).
   Zeni ada di dua tempat dalam save Toukiden 2: ringkasan (0x6F) dan data pemain (0x41EEB), u32 little-endian,
   tidak sejajar. Empat byte terakhir berkas = jumlah semua byte sebelumnya. Nilai diisi setiap kali berkas save
   dibuka untuk dibaca, jadi zeni kembali ke nominal itu tiap save dimuat (bukan dikunci saat bermain). */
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

/* play00_user.bin, play02_safe.bin, ... */
static int is_play_save(const char *path) {
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    if (strlen(name) < 15 || strncmp(name, "play", 4) || name[6] != '_') return 0;
    const char *tail = name + 7;
    return !strcmp(tail, "user.bin") || !strcmp(tail, "btle.bin") || !strcmp(tail, "chkp.bin") || !strcmp(tail, "safe.bin");
}

/* unlock_all_mitama: 250 catatan Mitama @0x51A91, 49 byte per catatan, nomor = urutan tabel nama Mitama (70 =
   Yoshitsune, dicocokkan dengan save). Hanya nomor 0-199 (nomor 209-226 kolaborasi/tambahan dibiarkan). Hanya
   catatan yang masih kosong persis yang diisi, dengan isi yang sama seperti Mitama yang baru didapat di game. */
#define MITAMA_AT 0x51A91u
#define MITAMA_SIZE 49u
#define MITAMA_COUNT 200u
static const uint8_t mitama_empty[13] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF };
static const uint8_t mitama_new[13]   = { 1, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0,    0xFF, 0xFF };

static unsigned unlock_mitama(uint8_t *data) {
    unsigned added = 0;
    for (unsigned k = 0; k < MITAMA_COUNT; k++) {
        uint8_t *record = data + MITAMA_AT + k * MITAMA_SIZE;
        if (memcmp(record, mitama_empty, sizeof mitama_empty)) continue;
        memcpy(record, mitama_new, sizeof mitama_new);
        added++;
    }
    return added;
}

/* max_mitama_skill: pada catatan Mitama yang dimiliki, byte 0 (tingkat, 1-3) dan byte 1-8 (level skill, 0-3) dinaikkan
   ke 3. Skill yang masih 0 dibiarkan 0 karena belum pasti ada tidaknya skill di slot itu. */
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

/* tulis di tempat (tanpa mengosongkan berkas dulu), jadi tulisan yang terputus tidak menghapus isi save */
static int patch_file(const char *path, const uint8_t *data) {
    FILE *f = fopen(path, "r+b");
    if (!f) return 0;
    const uint32_t part[4][2] = { { money_at[0], 4 }, { money_at[1], 4 }, { MITAMA_AT, MITAMA_COUNT * MITAMA_SIZE }, { SAVE_SIZE - 4, 4 } };
    int ok = 1;
    for (int k = 0; k < 4; k++) ok &= !fseek(f, (long)part[k][0], SEEK_SET) && fwrite(data + part[k][0], 1, part[k][1], f) == part[k][1];
    return !fclose(f) && ok;
}

static uint32_t byte_sum(const uint8_t *data) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < SAVE_SIZE - 4; i++) sum += data[i];
    return sum;
}

void hle_cheat_on_read(const char *path) {
    const char *money_setting = getenv("SENRAN_CHEAT_MONEY");
    const char *mitama_setting = getenv("SENRAN_CHEAT_MITAMA");
    const int want_money = money_setting && *money_setting;
    const int want_mitama = mitama_setting && *mitama_setting == '1';
    const char *skill_setting = getenv("SENRAN_CHEAT_MITAMASKILL");
    const int want_skill = skill_setting && *skill_setting == '1';
    if ((!want_money && !want_mitama && !want_skill) || !is_play_save(path)) return;
    struct stat st;
    if (stat(path, &st) || st.st_size != SAVE_SIZE) return;
    uint8_t *data = malloc(SAVE_SIZE);
    if (!data) return;
    FILE *f = fopen(path, "rb");
    const int loaded = f && fread(data, 1, SAVE_SIZE, f) == SAVE_SIZE;
    if (f) fclose(f);
    /* hanya berkas utuh: slot terisi (nama di 0x10), checksum cocok, dan kedua salinan zeni sama */
    if (!loaded || !data[0x10] || byte_sum(data) != get32(data + SAVE_SIZE - 4) || get32(data + money_at[0]) != get32(data + money_at[1])) {
        if (loaded && data[0x10]) fprintf(stderr, "[cheat] %s tidak dikenali, save tidak diubah\n", path);
        free(data);
        return;
    }
    const uint32_t before = get32(data + money_at[0]);
    const uint32_t money = want_money ? (uint32_t)strtoul(money_setting, NULL, 10) : before;
    const unsigned mitama = want_mitama ? unlock_mitama(data) : 0;
    const unsigned skill = want_skill ? max_mitama_skill(data) : 0;
    if (money != before || mitama || skill) {
        for (int k = 0; k < 2; k++) put32(data + money_at[k], money);
        put32(data + SAVE_SIZE - 4, byte_sum(data));
        const char *result = patch_file(path, data) ? "" : " (GAGAL ditulis)";
        if (money != before) fprintf(stderr, "[cheat] zeni %u -> %u di %s%s\n", before, money, path, result);
        if (mitama) fprintf(stderr, "[cheat] %u Mitama dibuka di %s%s\n", mitama, path, result);
        if (skill) fprintf(stderr, "[cheat] skill %u Mitama dimaksimalkan di %s%s\n", skill, path, result);
    }
    free(data);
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
