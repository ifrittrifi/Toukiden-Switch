# Toukiden 2 — PS Vita to Nintendo Switch

Proyek riset dan rekayasa balik untuk mengevaluasi kemungkinan port native **Toukiden 2 versi PS Vita** ke **Nintendo Switch**.

> **Status:** Format aset utama mulai terbaca; penampil model uji berjalan di Switch ([switch/](switch/)). Belum ada port game yang bisa dimainkan.
>
> Proyek ini hanya menyimpan dokumentasi, skrip analisis buatan proyek, dan laporan teknis. Jangan unggah dump game, executable asli, firmware, kunci, atau aset berhak cipta ke repository publik.

## Lingkungan kerja

- Sumber: dump PS Vita milik pengguna.
- Arsip yang sedang diaudit: `PCSE00940.zip`.
- Lingkungan analisis: Android + Termux.
- Target akhir yang dievaluasi: aplikasi homebrew Nintendo Switch (`.nro`).
- Repository: https://github.com/ifrittrifi/Toukiden-Switch

## Lokasi dump lokal

```text
/storage/emulated/0/ATOUKIDEN/PCSE00940.zip
```

File dump tetap berada di perangkat lokal dan tidak menjadi bagian dari repository.

## Prinsip teknis

1. Audit arsip dan identifikasi struktur paket sebelum ekstraksi.
2. Identifikasi executable, modul, format aset, dan dependensi runtime berdasarkan bukti dari dump.
3. Pelajari apakah logika game dapat dipertahankan melalui rekonstruksi atau penggunaan ulang komponen yang kompatibel.
4. Pisahkan kode game dari layanan platform, rendering, audio, input, filesystem, dan sistem operasi.
5. Jangan menganggap executable PS Vita dapat dijalankan langsung sebagai NRO. Arsitektur CPU, ABI, format executable, dan API platform harus dianalisis dan ditangani.
6. Prioritaskan eksperimen kecil yang dapat diverifikasi sebelum membangun runtime besar.

## Struktur repository

- `AUDIT/ZIP/` — inventaris dan integritas arsip.
- `AUDIT/EXECUTABLE/` — identifikasi dan analisis executable.
- `AUDIT/MODULES/` — inventaris modul dan dependensi.
- `AUDIT/ASSETS/` — format dan katalog aset.
- `RESEARCH/` — catatan reverse engineering dan keputusan teknis.
- `SCRIPTS/` — skrip analisis yang dibuat untuk proyek ini.
- `ARCHIVES/` — arsip laporan teks yang telah dikurasi; bukan aset game.

## Status dan progres

Lihat [ROADMAP.md](ROADMAP.md) untuk tahapan, status, dan hasil yang sudah diverifikasi.

## Batasan dan keamanan

- Semua analisis dilakukan terhadap salinan dump yang pengguna berhak gunakan.
- Jangan memasukkan data game berhak cipta ke repository publik.
- Jangan membagikan kunci dekripsi, kredensial, atau material sensitif.
- Catat versi alat, perintah, input, dan hasil agar temuan dapat direproduksi.
- Bedakan hasil terverifikasi, hipotesis, dan hal yang belum diketahui.

## Lisensi

Dokumentasi dan skrip orisinal proyek dapat diberi lisensi terpisah setelah ditentukan. Hak atas Toukiden 2, kode game, merek dagang, dan aset terkait tetap milik pemegang haknya.
