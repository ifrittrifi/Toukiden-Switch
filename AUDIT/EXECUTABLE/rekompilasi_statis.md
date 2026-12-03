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
  (`RESEARCH/armrecomp_vshl64_ssat.patch`): 52.750 / 52.751; sisa 1 `ldc2`,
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

## Berikutnya
1. Rekompilasi `libc` dan `libult` dari modul terdekripsi.
2. Lengkapi import yang kurang.
3. Link dan uji boot di host.
