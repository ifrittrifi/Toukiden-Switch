/* switch_ime.c — keyboard sistem Switch untuk sceImeDialog. */
#include <string.h>
#include <switch.h>

/* teks UTF-16 diakhiri nol; out minimal max+1 elemen. Hasil 1 = OK, 0 = dibatalkan atau gagal. */
int switch_keyboard(const uint16_t *title, const uint16_t *initial, uint16_t *out, uint32_t max) {
    static char header[256], first[1600], text[1600];
    memset(header, 0, sizeof header); memset(first, 0, sizeof first); memset(text, 0, sizeof text);
    utf16_to_utf8((uint8_t *)header, title, sizeof header - 1);
    utf16_to_utf8((uint8_t *)first, initial, sizeof first - 1);
    SwkbdConfig kbd;
    Result rc = swkbdCreate(&kbd, 0);
    if (R_FAILED(rc)) return 0;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetStringLenMax(&kbd, max < 500 ? max : 500);
    if (header[0]) swkbdConfigSetHeaderText(&kbd, header);
    if (first[0]) swkbdConfigSetInitialText(&kbd, first);
    rc = swkbdShow(&kbd, text, sizeof text);
    swkbdClose(&kbd);
    if (R_FAILED(rc)) return 0;
    const ssize_t n = utf8_to_utf16(out, (const uint8_t *)text, max);
    if (n < 0) return 0;
    out[(uint32_t)n < max ? (uint32_t)n : max] = 0;
    return 1;
}
