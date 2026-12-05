# Performa

Belum ada angka dari Switch. Ukur dulu, baru optimalkan.

- `perf_report=true` (bawaan di `config.ini`) menulis `[perf]`, `[cpu]`, dan
  `[prof]` ke `debug.log` tiap 600 frame, serta lonjakan di atas 70 ms.
- `fps_counter=true` menampilkan FPS di layar.
- Uji satu sesi yang melewati menu, markas, dan pertarungan, lalu kirim
  `debug.log`.
- PGO/LTO dikerjakan paling akhir.

## Optimasi dari SenranEV-Vita (commit 5cb4708), belum diuji di Toukiden
- Kunci heap malloc/free diputar dulu sebelum tidur lewat kernel.
- GPU naik dua tingkat (handheld 460,8 MHz).
- `parallel` dan `scene_stream` dihapus (permintaan pengguna: layar berkedip).
- Jalur cepat tanpa `pthread_once` di HLE thread.
- Profiler (`profil_pc=true` di config.ini, dengan rantai pemanggil) memantau `utama`, `FrameStepLoop`, dan thread tanpa nama.

## Pemangkasan pemborosan (2026-12-05), belum diuji di Switch

Temuan dari debug.log (build dengan parallel, resolusi 1.5):
- Battle berat: satu thread game tanpa nama memakai 94-98% satu inti, fps 13-16. GPU ~19 ms dan renderer
  ~22 ms per frame. Fungsi mana yang berat belum diketahui (perlu `profil_pc=true`).
- Layar ringan pada 30 fps: semua thread rendah, jadi tidak tampak busy-wait pembatas frame di sana.

Perubahan:
- Kode hasil rekompilasi: `MEM` dinyatakan const (`RECOMP_CODE`). Uji host x86_64 pada dua berkas: muat ulang
  MEM turun >94%, jumlah instruksi turun 5-6%. Efek ke fps di Switch belum diukur.
- Cache pipeline disimpan di thread latar; sebelumnya ditulis ke SD oleh thread renderer di tengah permainan.
