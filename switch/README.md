# Penampil model uji

Homebrew kecil untuk menampilkan satu mesh di Switch. Bukan port game.

1. Buat OBJ di perangkat sendiri:
   `python SCRIPTS/g1m_preview.py <folder_game> model.png --obj model.obj`
2. Salin `model.obj` ke `/toukiden/model.obj` di kartu SD.
3. Salin `toukiden-viewer.nro` (artifact dari GitHub Actions) ke `/switch/`.
4. Stik kiri: putar. Stik kanan: perbesar. Tombol +: keluar.

Jangan commit `model.obj` (aset berhak cipta).
