# Simulasi di Linux

Menjalankan kode game hasil rekompilasi, HLE, dan renderer yang sama dengan NRO, tanpa Switch dan tanpa layar.
GPU diganti driver perangkat lunak (SwiftShader). `host.cpp` = Switch tiruan, `layar.cpp` = tangkapan layar, `build.sh` = build.

- `SIM_TEKAN` naskah tombol, `SIM_DETIK` lama jalan, `SIM_GAMBAR` folder gambar, `SIM_RES` resolusi, `SIM_CFG` isi config.ini.
- Perubahan di source port hanya aktif dengan `-DSENRAN_SIM`; build NRO tidak berubah.
- Data game tidak disimpan di repo ini.

Batas: fps di sini bukan fps Switch. Yang bisa dipakai: beban kerja per frame, bug logika, gambar, dan perbandingan dua versi kode.

## Alat tambahan

- `ukur_draw.cpp`: `SIM_UKUR=<csv>` mencatat piksel tiap draw. `SIM_TANPA_DEPTH=1`: 0 piksel berarti di luar layar.
  `SIM_CULL_UJI=1`: draw yang akan dilewati tetap digambar dan ditandai, untuk membuktikan pikselnya nol.
- `periksa_shader.py`: membuktikan posisi vertex shader = matriks x vtxPos dengan 3.000 masukan acak (perlu dekompiler SPIR-V dan `sh.h` lokal).
- `adu_shader.py <lama.spv> <baru.spv>`: menjalankan dua vertex shader dengan 20.000 masukan acak yang sama dan membandingkan keluarannya bit per bit.
- `uji/uji_pvrt.cpp`: membandingkan pengurai tekstur PVRTC cepat dengan versi asli bit per bit (1.092 tekstur acak) dan mengukur waktunya.
