/* switch_input.c — Joy-Con / Pro Controller → tombol Vita (konstanta: vita-headers psp2common/ctrl.h).
   Pemetaan menurut posisi tombol: B Switch (bawah) = CROSS, A (kanan) = CIRCLE, X (atas) = TRIANGLE, Y (kiri) = SQUARE.
   L = LTRIGGER, R = RTRIGGER, ZL/ZR diatur di config.ini (bawaan L/R), + = START, - = SELECT. Layar sentuh belum dipetakan. */
#include <switch.h>
#include <pthread.h>
#include <stdint.h>

typedef struct { uint32_t buttons; uint8_t lx, ly, rx, ry; } HleInput;   /* sama dengan hle_sys.c */
extern HleInput hle_input_state;
unsigned switch_config_trigger(int right);   /* switch_setup.c: config.ini zl= dan zr= */

static uint8_t axis(int v) { int r = 128 + v * 127 / 32767; return (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r); }

void switch_input_poll(void) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static PadState pad; static int ready;
    static const struct { u64 nx; uint32_t vita; } map[] = {
        { HidNpadButton_Minus, 0x0001 }, { HidNpadButton_StickL, 0x0002 }, { HidNpadButton_StickR, 0x0004 }, { HidNpadButton_Plus, 0x0008 },
        { HidNpadButton_Up, 0x0010 }, { HidNpadButton_Right, 0x0020 }, { HidNpadButton_Down, 0x0040 }, { HidNpadButton_Left, 0x0080 },
        { HidNpadButton_L, 0x0100 }, { HidNpadButton_R, 0x0200 },
        { HidNpadButton_X, 0x1000 }, { HidNpadButton_A, 0x2000 }, { HidNpadButton_B, 0x4000 }, { HidNpadButton_Y, 0x8000 } };
    pthread_mutex_lock(&lock);
    if (!ready) { padConfigureInput(1, HidNpadStyleSet_NpadStandard); padInitializeDefault(&pad); ready = 1; }
    padUpdate(&pad);
    const u64 held = padGetButtons(&pad);
    uint32_t b = 0;
    for (unsigned i = 0; i < sizeof map / sizeof *map; i++) if (held & map[i].nx) b |= map[i].vita;
    if (held & HidNpadButton_ZL) b |= switch_config_trigger(0);
    if (held & HidNpadButton_ZR) b |= switch_config_trigger(1);
    const HidAnalogStickState l = padGetStickPos(&pad, 0), r = padGetStickPos(&pad, 1);
    hle_input_state.buttons = b;
    hle_input_state.lx = axis(l.x); hle_input_state.ly = axis(-l.y);   /* Vita: bawah = positif */
    hle_input_state.rx = axis(r.x); hle_input_state.ry = axis(-r.y);
    pthread_mutex_unlock(&lock);
}

/* kedua stik analog ditekan (L3 + R3) = minta rekaman grafis */
int switch_capture_combo(void) { return (hle_input_state.buttons & 0x0006) == 0x0006; }
/* R3 + tombol minus = ganti mode uji grafis */
int switch_mode_combo(void) { return (hle_input_state.buttons & 0x0007) == 0x0005; }
