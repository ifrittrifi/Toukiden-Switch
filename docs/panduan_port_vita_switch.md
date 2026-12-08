
# Port game PS Vita ke Nintendo Switch

Metode: rekompilasi statis ARMv7 -> C, HLE fungsi sistem Vita, perender Vulkan (NVK).
Contoh nyata: Toukiden 2 (PCSE00940), berbasis SenranEV-Vita.

## Aturan
- Hanya memakai game milik pengguna sendiri. Modul sudah terdekripsi disediakan pengguna.
- Repo yang berisi executable, aset, ikon resmi, atau hasil rekompilasi harus privat. Cek visibilitas sebelum push dan sebelum build.
- Jangan commit kunci, firmware, atau data game lain.
- Bedakan "ter-push", "ter-build", dan "teruji di konsol" saat melapor.

## Langkah
1. **Contoh acuan.** Mulai dari port yang sudah jalan (lapisan platform Switch, perender, audio, video). Jangan membangun dari nol atau membuat penampil aset dulu.
2. **Kumpulkan modul.** eboot.elf dan modul pendukung (libc, libfiber, libult, libsystemgesture), plus folder data game. Taruh ELF di `dump/`.
3. **Siapkan ELF.** `TOOLS/vita_elf_prep.py` dengan database NID dari vita-headers (versi dikunci).
4. **Rekompilasi.** `TOOLS/ci/recompile.sh <dump> <kerja> <vita-headers>`: llvm-objdump, armrecomp.py, recomp_link.py. Sesuaikan alamat override setjmp/fiber per game.
5. **Uji di host dulu.** Jalankan di PC/x86_64 sampai boot; catat fungsi yang belum ada.
6. **Lengkapi HLE** sesuai log: kernel, IO, display, input, audio, dialog, save data, trofi, DLC.
7. **Lapisan Switch.** Path SD, title ID, input, audio, crash handler yang menulis Toukiden2-Switch.log, config.ini.
8. **Build NRO** lewat GitHub Actions: devkitA64 (Docker) + SDK Vulkan dari MesaBO2-Switch. Beri judul dan ikon (JPEG 256x256).
9. **Pasang.** NRO, folder game, dan ELF di `/switch/<NamaPort>/`. Jalankan lewat title override.
10. **Siklus perbaikan.** Pengguna mengirim Toukiden2-Switch.log / crash report -> cari akar masalah -> perbaiki -> build -> uji lagi.
11. **Urutan target:** boot -> logo -> video pembuka -> menu judul -> input nama -> gameplay -> battle -> save/load.
12. **Gameplay.** Petakan tombol dan layar sentuh, periksa keyboard, save, dan DLC. Sediakan opsi ZL/ZR bila serangan tahan menyulitkan kamera.
13. **Performa** (setelah bisa dimainkan): ukur dengan perf_report; buang log berulang dan dump diagnostik; profiler hanya saat diminta; turunkan resolusi bila GPU membatasi; cari thread terberat bila CPU membatasi.

## Masalah yang pernah muncul
| Gejala | Penyebab | Perbaikan |
|---|---|---|
| Video crash saat dibuka | FFmpeg membaca `sdmc:` sebagai protokol | awali path dengan `file:` |
| Crash decode audio video | diduga balapan antar-thread (belum dipastikan) | mutex, lewati paket rusak |
| Keyboard tidak muncul | sceImeDialog hanya tiruan | panggil swkbd |
| Game sangat berat | log "ONCE" ternyata berulang ke SD | jadikan benar-benar sekali |
| Ikon rusak/kosong | icon.jpg tidak ikut di-build | sertakan, atau sisipkan ke NRO |
| Build gagal ambil SDK | berkas tertahan .gitignore / akses repo | periksa berkas benar-benar ada di remote |

## Cara bekerja dengan pengguna
Balas singkat dalam bahasa Indonesia. Setelah push ke GitHub, katakan "Repo telah diperbarui".
