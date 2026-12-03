# Toukiden 2 — Roadmap

**Target:** evaluasi dan pengembangan port native Toukiden 2 PS Vita ke Nintendo Switch.  
**Status proyek saat ini:** audit executable dan format aset.  
**Status build NRO:** penampil model uji berjalan di Switch (bukan port game).

## Legenda status

- **selesai** — langkah dan hasilnya sudah diverifikasi.
- **berlangsung** — sedang dikerjakan.
- **ditunda** — sengaja menunggu prasyarat atau keputusan.
- **belum dikerjakan** — belum dimulai.

## Tahapan

| Tahap | Status | Keterangan |
|---|---|---|
| 1. Audit integritas dan inventaris ZIP | selesai | Periksa ZIP, daftar entri, ukuran, ekstensi, dan flag enkripsi tanpa ekstraksi. |
| 2. Identifikasi struktur paket PS Vita | selesai | Temukan parameter paket, direktori sistem, executable, dan modul. |
| 3. Identifikasi executable utama | berlangsung | Tentukan format, arsitektur, header, segmen, dan metadata executable. |
| 4. Inventaris modul dan dependensi | belum dikerjakan | Petakan modul, impor, ekspor, dan hubungan antar-komponen. |
| 5. Audit format aset | berlangsung | Identifikasi arsip data, model, tekstur, animasi, audio, dan tabel. |
| 6. Pemetaan perilaku gameplay | belum dikerjakan | Telusuri karakter, gerakan, pertarungan, AI, kamera, misi, dan progres. |
| 7. Evaluasi penggunaan ulang kode | belum dikerjakan | Tentukan komponen yang dapat dipertahankan dan bagian yang membutuhkan adaptasi atau rekonstruksi. |
| 8. Desain runtime target | belum dikerjakan | Rancang lapisan filesystem, input, audio, rendering, memori, dan layanan platform. |
| 9. Proof of concept | selesai | Bangun eksperimen minimal yang membuktikan satu subsistem berjalan di target. |
| 10. Integrasi aset dan subsistem | belum dikerjakan | Integrasikan hasil yang telah tervalidasi secara bertahap. |
| 11. Build NRO dan pengujian | belum dikerjakan | Siapkan build homebrew, log diagnostik, dan pengujian pada perangkat/lingkungan target. |
| 12. Optimasi dan dokumentasi rilis | belum dikerjakan | Profil performa, perbaiki masalah, dan dokumentasikan batasan. |

## Kriteria penyelesaian audit ZIP

Tahap 1 dapat ditandai **selesai** setelah tersedia:

- hasil tes integritas ZIP;
- daftar lengkap path entri;
- jumlah file dan direktori;
- total ukuran terkompresi dan tidak terkompresi;
- distribusi ekstensi;
- daftar file terbesar;
- identifikasi entri yang memiliki flag enkripsi;
- laporan tersimpan di repository tanpa memasukkan konten game.

## Catatan metodologi

- Jangan mengekstrak seluruh arsip sebelum mengetahui kapasitas penyimpanan dan struktur isinya.
- Jangan menyimpulkan bahwa sebuah file terenkripsi hanya dari nama atau ekstensi; gunakan metadata dan pemeriksaan format yang aman.
- Jangan mengasumsikan format executable atau engine sebelum memeriksa header dan struktur nyata.
- Setiap perubahan status harus didukung laporan atau hasil uji yang dapat ditinjau.
- Perbarui README dan roadmap setelah setiap tonggak penting.

## Hasil uji di perangkat target (2026-12-03)

`switch/` (build lewat GitHub Actions) dijalankan sebagai homebrew di Switch:
tampil bentuk uji, lalu satu mesh dari dump sendiri (`sdmc:/toukiden/model.obj`)
berhasil ditampilkan menurut laporan pemilik perangkat. Rendering memakai CPU,
tanpa tekstur, tulang, atau animasi. Ini membuktikan jalur aset ke target,
bukan kemampuan menjalankan kode game.
