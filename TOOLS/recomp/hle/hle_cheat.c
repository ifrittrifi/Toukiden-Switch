/* hle_cheat.c — cheat unlimited_money, no_craft_material, dan unlock_all_equipment (config.ini, bawaan false).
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

/* tulis di tempat (tanpa mengosongkan berkas dulu), jadi tulisan yang terputus tidak menghapus isi save */
static int patch_file(const char *path, const uint8_t *data) {
    FILE *f = fopen(path, "r+b");
    if (!f) return 0;
    const uint32_t at[3] = { money_at[0], money_at[1], SAVE_SIZE - 4 };
    int ok = 1;
    for (int k = 0; k < 3; k++) ok &= !fseek(f, (long)at[k], SEEK_SET) && fwrite(data + at[k], 1, 4, f) == 4;
    return !fclose(f) && ok;
}

void hle_cheat_on_read(const char *path) {
    const char *setting = getenv("SENRAN_CHEAT_MONEY");
    if (!setting || !*setting || !is_play_save(path)) return;
    const uint32_t money = (uint32_t)strtoul(setting, NULL, 10);
    struct stat st;
    if (stat(path, &st) || st.st_size != SAVE_SIZE) return;
    uint8_t *data = malloc(SAVE_SIZE);
    if (!data) return;
    FILE *f = fopen(path, "rb");
    const int loaded = f && fread(data, 1, SAVE_SIZE, f) == SAVE_SIZE;
    if (f) fclose(f);
    uint32_t sum = 0;
    for (uint32_t i = 0; loaded && i < SAVE_SIZE - 4; i++) sum += data[i];
    /* hanya berkas utuh: slot terisi (nama di 0x10), checksum cocok, dan kedua salinan zeni sama */
    if (!loaded || !data[0x10] || sum != get32(data + SAVE_SIZE - 4) || get32(data + money_at[0]) != get32(data + money_at[1])) {
        if (loaded && data[0x10]) fprintf(stderr, "[cheat] %s tidak dikenali, zeni tidak diubah\n", path);
        free(data);
        return;
    }
    const uint32_t before = get32(data + money_at[0]);
    if (before != money) {
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < 4; i++) sum -= data[money_at[k] + i];
            put32(data + money_at[k], money);
            for (int i = 0; i < 4; i++) sum += data[money_at[k] + i];
        }
        put32(data + SAVE_SIZE - 4, sum);
        const int ok = patch_file(path, data);
        fprintf(stderr, "[cheat] zeni %u -> %u di %s%s\n", before, money, path, ok ? "" : " (GAGAL ditulis)");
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
