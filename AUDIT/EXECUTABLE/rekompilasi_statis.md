# Uji rekompilasi statis eboot (2026-12-03)

Input: ELF terdekripsi milik pengguna (10.945.608 byte,
sha1 `b5b4454dc42d7fc3c115728d64c2e6f830464ee9`). File dan kode hasil translasi
**tidak** disimpan di repository.

Alat: `TOOLS/` dari [SenranEV-Vita](https://github.com/ifrittrifi/SenranEV-Vita)
(GPL-2.0), `llvm-objdump` 18, NID dari vitasdk/vita-headers.

## Hasil
- Modul `Toukiden2_Release`, ET_SCE_RELEXEC, ARM
- 53.279 fungsi (exidx), kode 0x81000000-0x818124E4, 553 stub import
- Translasi awal: 52.159 / 52.751 fungsi lengkap (98,88%)
- Setelah menambah `vshl.i64`, `vshr.u64/s64`, `ssat`
  (`RESEARCH/senran_tools_toukiden.patch`): 52.750 / 52.751; sisa 1 `ldc2`,
  1 fungsi ARM dilewati
- 135 file C (keluaran + tautan) terkompilasi tanpa error di x86_64
  (`clang -O0`). Belum di-link, belum dijalankan, belum dikompilasi untuk AArch64.
- Kebenaran perilaku instruksi baru belum diuji.

## Import yang sudah ada penanganannya di kode Senran
Perkiraan lewat pencocokan nama: **395 / 553**. Ada nama bukan berarti
fungsinya lengkap (sebagian stub).

Celah utama: SceNgs 0/32, SceAvPlayer 0/16, SceSystemGesture 0/8,
SceUlt 0/7 (di Senran dipenuhi dengan merekompilasi libult),
SceAudiodecUser 0/7, SceAudio 0/5, SceDisplay 0/4 (mungkin ditangani lapisan
lain; belum diperiksa).

## Link dan boot di host (x86_64)
Modul: `eboot`, `libc` (fallback), `libfiber`, `libult`, `libsystemgesture`;
54.581 fungsi, 611 import (83 dipenuhi modul asli, 528 HLE).

Penyesuaian terhadap alat Senran (semua di `RESEARCH/senran_tools_toukiden.patch`,
diterapkan pada SenranEV-Vita commit `bb055d6`):
- alamat `hle_fiber.c` dipindah ke libfiber Toukiden (0x80508000)
- `hle_crt.c`/`hle_stdio.c` toleran terhadap variabel import yang tidak ada
- satu langkah manual pada `recomp_vars.h` hasil generator:
  `VAR_SceLibc_36878958` (_Touptab) = 0x803613F0 dan
  `VAR_SceLibc_3CE6109D` (_Ctype) = 0x80360158, ekspor `libc.elf`

Perintah: `armrecomp.py` per modul (libfiber memakai
`--override 80508000,80508064,80508098,805080B0,805080E4 --setjmp 80508098`),
lalu `recomp_link.py OUT w_libc:..:fallback:nostart w_libfiber:.. w_libult:..
w_libsystemgesture:.. work:..`, lalu `build_host.sh` (`CC=clang OPT=0`).

Hasil boot: libfiber, libult, libsystemgesture start; GXM/renderer siap;
`module_start` game berjalan dan berhenti di import yang belum ada:
`sceKernelGetLwMutexInfo`. Belum ada gambar, aset game belum dipasang.

## Berikutnya
1. Tambah HLE `sceKernelGetLwMutexInfo`, lalu import berikutnya satu per satu.
2. Uji dengan folder game lengkap (aset).
3. Audio (NGS) dan video; lalu build AArch64 untuk Switch.
