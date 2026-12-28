# Simulasi di Linux

Menjalankan kode game hasil rekompilasi, HLE, dan renderer yang sama dengan NRO, tanpa Switch dan tanpa layar.
GPU diganti driver perangkat lunak (SwiftShader). `host.cpp` = Switch tiruan, `layar.cpp` = tangkapan layar, `build.sh` = build.

- `SIM_TEKAN` naskah tombol, `SIM_DETIK` lama jalan, `SIM_GAMBAR` folder gambar, `SIM_RES` resolusi, `SIM_CFG` isi config.ini.
- Perubahan di source port hanya aktif dengan `-DSENRAN_SIM`; build NRO tidak berubah.
- Data game tidak disimpan di repo ini.

Batas: fps di sini bukan fps Switch. Yang bisa dipakai: beban kerja per frame, bug logika, gambar, dan perbandingan dua versi kode.
