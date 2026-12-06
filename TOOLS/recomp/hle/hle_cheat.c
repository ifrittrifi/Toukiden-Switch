/* hle_cheat.c — cheat unlimited_money (config.ini, bawaan false).
   Zeni ada di dua tempat dalam save Toukiden 2: ringkasan (0x6F) dan data pemain (0x41EEB), u32 little-endian,
   tidak sejajar. Empat byte terakhir berkas = jumlah semua byte sebelumnya. Nilai diisi setiap kali berkas save
   dibuka untuk dibaca, jadi zeni kembali ke nominal itu tiap save dimuat (bukan dikunci saat bermain). */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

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

static int write_file(const char *path, const uint8_t *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    const int ok = fwrite(data, 1, size, f) == size;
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
        char backup[1100];
        snprintf(backup, sizeof backup, "%s.sebelum-cheat", path);
        if (stat(backup, &st) && !write_file(backup, data, SAVE_SIZE)) {   /* cadangan sekali saja */
            fprintf(stderr, "[cheat] cadangan %s gagal dibuat, zeni tidak diubah\n", backup);
            remove(backup);
        } else {
            for (int k = 0; k < 2; k++) {
                for (int i = 0; i < 4; i++) sum -= data[money_at[k] + i];
                put32(data + money_at[k], money);
                for (int i = 0; i < 4; i++) sum += data[money_at[k] + i];
            }
            put32(data + SAVE_SIZE - 4, sum);
            const int ok = write_file(path, data, SAVE_SIZE);
            fprintf(stderr, "[cheat] zeni %u -> %u di %s%s\n", before, money, path, ok ? "" : " (GAGAL ditulis)");
        }
    }
    free(data);
}
