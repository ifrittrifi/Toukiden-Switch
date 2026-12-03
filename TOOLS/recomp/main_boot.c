/* main_boot.c — uji boot di host: muat semua modul (urutan recomp_modules), jalankan module_start pustaka, lalu eboot. */
#include "recomp_funcs.h"
#include "recomp_modules.h"
#include "hle/guest_heap.h"
#ifdef __SWITCH__
void switch_setup(void);
#endif
#include <stdio.h>
#include <stdlib.h>
int rt_load_image_checked(const char *path, uint32_t expect_vaddr);
void hle_init_vars(void);
int compat_gxm_init(void);
void hle_thread_attach_main(CPU *c);

int main(int argc, char **argv) {
    (void)argc; (void)argv;
#ifdef __SWITCH__
    switch_setup();
#endif
    /* modul terdekripsi (eboot.elf, libc.elf, ...) satu folder dengan aset game (app0:):
       $SENRAN_VITADUMP, default $SENRAN_GAME_ROOT, default "PCSE00940" */
    const char *vd = getenv("SENRAN_VITADUMP"); if (!vd) vd = getenv("SENRAN_GAME_ROOT"); if (!vd) vd = "PCSE00940";
    for (unsigned i = 0; i < recomp_module_count; i++) {
        char p[1024]; snprintf(p, sizeof p, "%s/%s", vd, recomp_modules[i].image);
        if (rt_load_image_checked(p, recomp_modules[i].seg0_vaddr)) { fprintf(stderr, "gagal muat %s\n", p); return 1; }
    }
    hle_init_vars();
    if (!getenv("SENRAN_NO_GXM") && compat_gxm_init()) { puts("GXM init gagal"); return 2; }
    static CPU c;
    hle_thread_attach_main(&c);
    for (unsigned i = 0; i < recomp_module_count; i++) {
        if (!recomp_modules[i].start) continue;
        memset(c.r, 0, sizeof c.r);
        c.r[13] = GUEST_STACK_END; c.r[14] = 0xDEAD0001u;
        fprintf(stderr, "[boot] module_start %s\n", recomp_modules[i].name);
        recomp_modules[i].start(&c);
        fprintf(stderr, "[boot] module_start %s -> %08X\n", recomp_modules[i].name, c.r[0]);
    }
    return 0;
}
