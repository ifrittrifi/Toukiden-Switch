# Rencana performa (ukur dulu, perbaiki sesudahnya)

Acuan: panduan pemetaan pemborosan dari port PES 2017 (milik pemilik projek) dan
`docs/switch-performance-plan.md` di Pes2017-Switch.

## Status
Belum ada build Switch, jadi **belum ada angka performa Switch**. Angka host
(x86_64, Mesa llvmpipe 2 inti, kode `-O0`) tidak boleh dipakai untuk menyimpulkan
performa Switch.

## Alat ukur yang sudah ada (`hle_perf.c`, bagian dari patch)
`PERF_REPORT=300` mencatat per 300 flip: fps, ms rata-rata dan maksimum, draw dan
scene per frame, waktu tertahan di antrean display; lonjakan di atas
`PERF_SPIKE_MS` (70) dicatat, maksimal 20.

Uji host sampai pembuatan karakter: 8,9-10,2 fps; 91-103 ms dari 98-112 ms per
frame habis menunggu antrean display (perender perangkat lunak); 4-44 draw/frame.

## Pemborosan yang sudah ditangani
- Import yang belum ada kini dicatat sekali, bukan setiap panggilan.

## Wajib untuk build Switch
- Kode hasil rekompilasi `-O2` (host masih `-O0`), `-ffunction-sections` dan
  `--gc-sections`; `-O3`/LTO/PGO hanya setelah diukur dan kode stabil.
- Tanpa `HLE_PROBE`, `AUTO_PRESS`, jejak I/O, dan log renderer per frame.
- Cache shader di SD; kompilasi pertama tidak boleh memblok frame.
- Jangan mematikan sinkronisasi atau menurunkan kualitas diam-diam.

## Belum ada
- [ ] Waktu GPU per pass
- [ ] Hitungan tunggu fence (slot, game, write-back)
- [ ] Hitungan shader dikompilasi saat bermain
- [ ] Dump otomatis per jenis scene dan dump manual
- [ ] Profil CPU + peta fungsi dari build yang sama
- [ ] `config.ini` otomatis
