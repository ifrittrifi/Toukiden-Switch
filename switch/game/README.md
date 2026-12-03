# Port Toukiden 2 (Vulkan / NVK lewat MesaBO2)

Status: **belum pernah dikompilasi untuk Switch dan belum dijalankan di konsol.**
Yang sudah diuji di host: rekompilasi lima modul dengan skrip ini dan kompilasi
berkas C (HLE + seluruh hasil rekompilasi, -O0) tanpa fungsi ganda. Perender C++ dan
lapisan Switch belum diuji di sini.

Basis: SenranEV-Vita (GPL-2.0) commit `2076873` + `toukiden-vulkan.patch`.
Driver Vulkan, stub libelf, dan pengunduh SDK: MesaBO2-Switch `dd1c97d`.

## Membangun (hanya di repo privat)
1. Repository yang dipakai build harus **privat** (boleh repo ini selagi privat).
2. Buat branch `dump` berisi folder `dump/`: `eboot.elf`, `libc.elf`,
   `libfiber.elf`, `libult.elf`, `libsystemgesture.elf` (atau satu zip).
3. Salin `build-nro.yml` ke `.github/workflows/build-nro.yml`.
4. Di repo MesaBO2-Switch: Settings > Actions > General > Access >
   "Accessible from repositories owned by the user".
5. Tab Actions > toukiden-nro > Run workflow.

Bila gagal, kirim isi artifact `build-report`.

## Kartu SD
```
/switch/Toukiden2-Switch/Toukiden2-Switch.nro
/switch/Toukiden2-Switch/PCSE00940/          isi folder game (data/, sce_sys/, ...)
/switch/Toukiden2-Switch/PCSE00940/eboot.elf (+ empat .elf lain di folder yang sama)
```
Jalankan lewat *title override* (tahan R saat membuka game), bukan Album.
Berkas `debug.log` dan `config.ini` dibuat di `/switch/Toukiden2-Switch/`.

## Kekurangan yang diketahui
- `SceAudiodec` masih bisu.
- Sejumlah fungsi sistem belum ada; dicatat sekali di `debug.log`
  ("HLE belum ada") dan mengembalikan 0.
- Belum ada angka performa dari konsol. `perf_report=true` (bawaan) menulis
  `[perf]`, `[cpu]`, dan `[prof]` ke log.

**Sebelum repository ini dijadikan publik lagi:** hapus branch `dump` serta
artifact dan riwayat run workflow `toukiden-nro`.
