# Toukiden 2 — port PS Vita (PCSE00940) ke Nintendo Switch

Rekompilasi statis ARMv7 → C, HLE sistem Vita, dan perender Vulkan (NVK) lewat
SDK dari MesaBO2-Switch.

**Status: belum ada NRO.** Belum pernah dikompilasi untuk Switch atau dijalankan
di konsol.

## Hasil uji sejauh ini (host x86_64, versi OpenGL, 2026-12-03)
Layar judul, menu utama, dan pembuatan karakter (model 3D) tampil. Saat itu audio
bisu, video dilewati, dan tombol ditekan otomatis. Pertarungan dan save belum
diuji. Basis kode sekarang (Vulkan, audio, video) baru diuji sebatas rekompilasi
dan kompilasi berkas C di host.

## Struktur
- `TOOLS/` — rekompiler, HLE, skrip build
- `SOURCE/PLATFORM/` — lapisan Switch dan perekat perender
- `THIRD_PARTY/` — Vita3K dan pustaka lain (lihat `THIRD_PARTY/README.md`)
- `docs/` — format LINKDATA, catatan performa

## Build (GitHub Actions, repository harus privat)
Modul terdekripsi milik pengguna ada di folder `dump/`:
`eboot.elf`, `libc.elf`, `libfiber.elf`, `libult.elf`, `libsystemgesture.elf`.
Workflow `toukiden-nro` menghasilkan artifact `Toukiden2-Switch` (NRO) dan
`build-report`. MesaBO2-Switch harus mengizinkan akses dari repo ini
(Settings → Actions → General → Access).

## Kartu SD
```
/switch/Toukiden2-Switch/Toukiden2-Switch.nro
/switch/Toukiden2-Switch/PCSE00940/     isi folder game + lima berkas .elf
```
Jalankan lewat *title override* (tahan R saat membuka game), bukan Album.
`Toukiden2-Switch.log` dan `config.ini` dibuat di `/switch/Toukiden2-Switch/`.

## Kekurangan yang diketahui
- `SceAudiodec` bisu.
- Sejumlah fungsi sistem belum ada; dicatat sekali di `Toukiden2-Switch.log`
  ("HLE belum ada") dan mengembalikan 0.

## Aturan data
**Repository ini harus tetap privat:** folder `dump/` berisi executable game dan
tersimpan di riwayat git. Menghapus foldernya saja tidak cukup untuk
menjadikannya publik; riwayat harus dibersihkan (atau buat repository baru), dan
artifact serta riwayat run `toukiden-nro` dihapus. Jangan memasukkan kunci atau
aset game lain.

## Lisensi dan asal kode
GPL-2.0 (`LICENSE`). Basis: [SenranEV-Vita](https://github.com/ifrittrifi/SenranEV-Vita)
commit `2076873`; perender dan modul dari Vita3K.
