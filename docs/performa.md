# Performa

Belum ada angka dari Switch. Ukur dulu, baru optimalkan.

- `perf_report=true` (bawaan di `config.ini`) menulis `[perf]`, `[cpu]`, dan
  `[prof]` ke `debug.log` tiap 600 frame, serta lonjakan di atas 70 ms.
- `fps_counter=true` menampilkan FPS di layar.
- Uji satu sesi yang melewati menu, markas, dan pertarungan, lalu kirim
  `debug.log`.
- PGO/LTO dikerjakan paling akhir.
