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
