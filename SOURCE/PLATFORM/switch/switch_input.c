/* switch_input.c — Joy-Con / Pro Controller → tombol Vita (konstanta: vita-headers psp2common/ctrl.h).
   Pemetaan menurut posisi tombol: B Switch (bawah) = CROSS, A (kanan) = CIRCLE, X (atas) = TRIANGLE, Y (kiri) = SQUARE.
   L = LTRIGGER, R = RTRIGGER, ZL/ZR diatur di config.ini (bawaan ZL = demon hand, ZR = lock/penahan serangan), + = START, - = SELECT.
   Layar sentuh hanya ditiru untuk demon hand (pemicu "demon") dan lari (R3). */
#include <switch.h>
#include <pthread.h>
#include <stdint.h>

typedef struct { uint32_t buttons; uint8_t lx, ly, rx, ry, touch; } HleInput;   /* sama dengan hle_sys.c */
extern HleInput hle_input_state;
unsigned switch_config_trigger(int right);   /* switch_setup.c: config.ini zl= dan zr= */
int switch_config_r3_run(void);             /* switch_setup.c: config.ini r3= */

static uint8_t axis(int v) { int r = 128 + v * 127 / 32767; return (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r); }

/* Kunci serangan: selama R atau pemicu "lock" ditahan, hanya SATU tombol serangan (△ ○ □ = X A Y Switch) yang aktif, yaitu yang
   terakhir ditekan, dan tetap terbaca ditahan walau jari sudah dilepas. Ditekan bersamaan: dipilih satu.
   Pemicu "lock" (bawaan ZR): menekan lagi tombol yang sedang tertahan melepasnya; tekan sekali lagi menahannya kembali.
   Tombol R saja tidak memakai aturan lepas ini. Semua tahanan lepas saat pemicu dilepas. */
#define TRIGGER_LOCK 0x80000000u
#define TRIGGER_RUN  0x40000000u
#define TRIGGER_DEMON 0x20000000u
#define ATTACK_MASK (0x1000u | 0x2000u | 0x8000u)
static uint32_t apply_triggers(uint32_t b, uint32_t zl, uint32_t zr) {
    static uint32_t latched, before;
    static int locked;   /* kunci sudah aktif pada pembacaan sebelumnya */
    const uint32_t attack = b & ATTACK_MASK;
    if (((zl | zr) & TRIGGER_LOCK) || (b & 0x0200u)) {   /* tombol R juga mengunci; bit R-nya tetap terkirim */
        uint32_t pick = attack & ~before;          /* tombol yang baru ditekan */
        if (!pick && !latched && !locked) pick = attack;   /* sudah ditahan sebelum pemicu ditekan */
        pick &= 0u - pick;                         /* sisakan satu bit */
        if (pick) latched = (pick == latched && ((zl | zr) & TRIGGER_LOCK)) ? 0 : pick;
        locked = 1;
        b = (b & ~ATTACK_MASK) | latched;
    } else
        latched = 0, locked = 0;
    before = attack;
    return b | ((zl | zr) & ~(TRIGGER_LOCK | TRIGGER_RUN | TRIGGER_DEMON));
}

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
    const unsigned zl = (held & HidNpadButton_ZL) ? switch_config_trigger(0) : 0;
    const unsigned zr = (held & HidNpadButton_ZR) ? switch_config_trigger(1) : 0;
    b = apply_triggers(b, zl, zr);
    const HidAnalogStickState l = padGetStickPos(&pad, 0), r = padGetStickPos(&pad, 1);
    hle_input_state.buttons = b;
    hle_input_state.lx = axis(l.x); hle_input_state.ly = axis(-l.y);   /* Vita: bawah = positif */
    hle_input_state.rx = axis(r.x); hle_input_state.ry = axis(-r.y);
    uint8_t touch = ((zl | zr) & TRIGGER_RUN) ? 1 : 0;
    if ((zl | zr) & TRIGGER_DEMON) touch |= 2;
    if ((held & HidNpadButton_StickR) && !(held & HidNpadButton_StickL) && switch_config_r3_run()) touch |= 1;   /* L3+R3 = rekaman diagnostik */
    hle_input_state.touch = touch;
    pthread_mutex_unlock(&lock);
}

/* kedua stik analog ditekan (L3 + R3) = minta rekaman grafis */
int switch_capture_combo(void) { return (hle_input_state.buttons & 0x0006) == 0x0006; }
/* R3 + tombol minus = ganti mode uji grafis */
int switch_mode_combo(void) { return (hle_input_state.buttons & 0x0007) == 0x0005; }
