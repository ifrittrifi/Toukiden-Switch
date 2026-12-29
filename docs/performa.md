# Performa

Belum ada angka dari Switch. Ukur dulu, baru optimalkan.

- `perf_report=true` (bawaan di `config.ini`) menulis `[perf]`, `[cpu]`, dan
  `[prof]` ke `Toukiden2-Switch.log` tiap 600 frame, serta lonjakan di atas 70 ms.
- `fps_counter=true` menampilkan FPS di layar.
- Uji satu sesi yang melewati menu, markas, dan pertarungan, lalu kirim
  `Toukiden2-Switch.log`.
- PGO/LTO dikerjakan paling akhir.

## Optimasi dari SenranEV-Vita (commit 5cb4708), belum diuji di Toukiden
- Kunci heap malloc/free diputar dulu sebelum tidur lewat kernel.
- GPU naik dua tingkat (handheld 460,8 MHz).
- `parallel` (bawaan aktif): game boleh mendahului renderer satu scene. `scene_stream` (bawaan aktif): scene dikirim
  tiap 96 draw. Sempat dihapus, dikembalikan atas permintaan pengguna; belum ada kedipan yang terlihat di proyek ini.
- Jalur cepat tanpa `pthread_once` di HLE thread.
- Profiler (`profil_pc=true` di config.ini, dengan rantai pemanggil) memantau `utama`, `FrameStepLoop`, dan thread tanpa nama.

## Pemangkasan pemborosan (2026-12-05), belum diuji di Switch

Temuan dari Toukiden2-Switch.log (build dengan parallel, resolusi 1.5):
- Battle berat: satu thread game tanpa nama memakai 94-98% satu inti, fps 13-16. GPU ~19 ms dan renderer
  ~22 ms per frame. Fungsi mana yang berat belum diketahui (perlu `profil_pc=true`).
- Layar ringan pada 30 fps: semua thread rendah, jadi tidak tampak busy-wait pembatas frame di sana.

Perubahan:
- Kode hasil rekompilasi: `MEM` dinyatakan const (`RECOMP_CODE`). Uji host x86_64 pada dua berkas: muat ulang
  MEM turun >94%, jumlah instruksi turun 5-6%. Efek ke fps di Switch belum diukur.
- Cache pipeline disimpan di thread latar; sebelumnya ditulis ke SD oleh thread renderer di tengah permainan.

## Profil battle berat (2026-12-05, profil_pc=true)

- Thread utama: ~52-63% waktunya menunggu kunci (svcArbitrateLock), antara lain sceNgsVoiceGetInfo dan
  lock_params (mesin suara NGS). Renderer sebagian besar menganggur.
- Sampel "tanpa-nama" mencampur beberapa thread; bagian yang sibuk didominasi av_bessel_i0, build_filter,
  resample_linear_float dan fungsi trigonometri: filter resampler dibangun ulang terus saat nada suara berubah.
  Dugaan: thread inilah yang memegang kunci yang ditunggu thread utama. Belum dibuktikan dengan uji ulang.
- Perbaikan: phase_shift=6, filter_size=16, linear_interp. Uji host x86_64 (libswresample): inisialisasi
  0,49 -> 0,033 ms; SNR sinus 440/3000/8000 Hz 69/91/91 dB.
- Perbaikan kecil: getenv("SENRAN_DUMP_WORDS") dipanggil di tiap panggilan HLE, kini sekali saja.

## Hasil uji setelah perbaikan resampler (Toukiden2-Switch.log 2026-12-05 siang)

- Battle (400-570 draw): 21-29 fps; sebelumnya 11-16 fps pada pertarungan berat. Adegan tidak identik.
- Thread game tanpa nama tersibuk: 5-28% (sebelumnya 91-97%). Antrean audio kehabisan: 5 (sebelumnya >1200).
- Belum selesai: freeze sekitar video movie012 (penyebab belum diketahui; log berhenti tanpa pesan) dan
  bayangan yang memanjang. Ditambahkan penjaga macet: baris [macet] bila 10 detik tanpa frame baru.

Log kedua (2c859627): freeze berupa layar yang tetap mengirim frame (30 fps, 6 draw) sesudah thread pemuatan
stage dibuat; CFileReadThread berhenti memakai CPU sejak swap#2400 (di tiga log lain selalu aktif). Dugaan:
thread pembaca file tersangkut. Penjaga macet kini juga bisa dipicu dengan menahan L3+R3 selama 3 detik.

## Macet: sinyal lwcond hilang

`sceKernelWaitLwCond` melepas lwmutex sebelum mendaftar sebagai penunggu, sehingga sinyal yang datang di celah itu hilang.
Uji tekan di host (antrean kerja, 3 pekerja): kode lama macet setelah 16-5353 pekerjaan, kode baru menyelesaikan 200000.
Gejala di konsol (log 14df3e28): thread utama menunggu event flag di `f_8151AE10`. Bahwa bug ini penyebabnya belum terbukti di konsol.

## Profiler: FrameStepLoop belum pernah terekam

Log 14df3e28: FrameStepLoop memakai CPU 57% saat battle tetapi tidak ada baris `[prof] FrameStepLoop`, karena thread tanpa nama mengisi 10 jatah sampel lebih dulu. Thread bernama kini didahulukan.
Pembatas lain yang terlihat: thread utama menunggu renderer di akhir tiap scene (mode `parallel` kini dikembalikan, efeknya belum diukur).

## Pelacak NaN dihapus (macet 14 detik)

Log 2b0df4be: tiap laporan pelacak NaN membaca `symbols.txt` dari romfs untuk menulis jejak panggilan; 12 laporan beruntun menghentikan game 14 detik di sekitar frame 12000. Pelacak dihapus.
Catatan untuk bayangan memanjang: uniform `mL2P`, `mW2P`, `mBW2P`, `mP2S`, `mL2` pernah berisi NaN (7FC00000), dikirim lewat `f_814A68C8` (dari `f_814A1790`). Belum terbukti berhubungan dengan bayangan.

Kandidat berikutnya: `XXH3` (hash tekstur) 11-12% sampel thread renderer; `FrameStepLoop` 56-66% CPU dengan pola periksa lalu `sceKernelDelayThread`.

## Spin penunggu vblank (panduan peta CPU/GPU: S1)

`f_8145250C` menunggu `sceDisplayGetVcount` bertambah dengan `sceKernelDelayThread(1)` berulang (lewat `f_81461186`).
Ini cocok dengan FrameStepLoop 56-66% CPU yang hampir tetap walau beban adegan berubah (log 2b0df4be).
Jeda di bawah 100 us kini dibulatkan menjadi 100 us. Efek di konsol belum diukur: yang diharapkan CPU FrameStepLoop turun, fps tidak turun.

## Hash tekstur diulang tiap potongan scene_stream (2026-12-05 sore)

Log 3bbf63ce: XXH3 sekitar 14-15% sampel thread renderer. Dengan `scene_stream`, tiap potongan 96 draw dianggap daftar
perintah baru sehingga tekstur yang sama di-hash ulang dalam satu scene (sekitar 700 draw/frame).
Potongan lanjutan kini tidak lagi menaikkan generasi hash. Efek di Switch belum diukur.

Belum diselidiki: thread utama 33% menunggu renderer (`wait_for_status`) dan 19% di `sceKernelDelayThread`; memmove 6-7% di renderer.

## Panggilan tak langsung (call_indirect)

Profil 3bbf63ce: `call_indirect` sendiri 12-13% sampel FrameStepLoop dan ~3,5% sampel thread utama (pencarian biner di
tabel puluhan ribu fungsi). Kini ada tembolok 16384 slot yang selalu diverifikasi dengan alamat (aman antar-thread).
Uji host: hasil panggilan benar dengan 8 thread; 89 -> 4 ns per panggilan (x86, 600 target; bukan angka Switch).
Belum diukur di konsol.

Catatan: sampel `svcSleepThread`/`svcWaitProcessWideKeyAtomic` adalah thread yang tidur, bukan CPU terbuang.
Profiler kini juga mencatat pemanggil fungsi tunggu di thread renderer (svcSendSyncRequest ~22%, asalnya belum diketahui).

## Cache shader tidak pernah dimuat (diperbaiki, belum diuji di konsol)

`renderer::get_shaders_cache_hashs` tidak pernah dipanggil, sehingga `.spv` dan pipeline cache yang disimpan
tidak pernah dibaca: setiap game dibuka, semua shader diterjemahkan ulang dan ditulis lagi ke SD
(log: 212 / 105 / 98 kali "Generating vulkan spv shader").

Sekarang cache dimuat saat start. Cache dibuang kalau build berbeda (`build.txt`), `.spv` tanpa awalan SPIR-V
diabaikan, dan berkas cache ditulis lewat berkas sementara. Yang diharapkan berkurang adalah patah-patah saat
shader pertama kali muncul, mulai dari sesi kedua; fps stabil tidak berubah.
Cek di log: `Cache shader: dimuat (N entri)` pada pembukaan kedua.

## Log d2147137 (2026-12-06), perubahan belum diuji di Switch

- Patah 130-260 ms tepat di swap kelipatan 600: bersamaan dengan laporan `perf_report`/`profil_pc` ke SD.
  Untuk bermain, set keduanya `false`.
- Dengan `perf_report=false`, penghitung swap tidak naik sehingga pipeline async tidak pernah aktif (diperbaiki).
- Hash ulang 170-240 tekstur (9-14 MB, 4-7 ms) per frame dengan isi hampir tidak pernah berubah; ulangan dalam
  satu frame hanya 0,13 ms. `hash_hemat` (bawaan aktif): tekstur >= 32 KB yang tidak berubah 30 frame diperiksa
  tiap 4 frame. Risiko: perubahan isi bisa tampil terlambat sampai 3 frame.
- Video: konversi YUV ke RGB (sekitar 23% sampel renderer) kini 4 piksel sekaligus; hasil identik di uji host,
  1,37 -> 0,94 ms per frame di x86 (bukan angka Switch). Video diunggah di sekitar separuh swap, jadi isinya 30 fps.
- Tembolok tekstur: banyak yang dibuang saat ganti area, hanya 1-2 yang dimuat ulang; batas 1024 dibiarkan.

## Tahap simulasi (28 Des 2026, branch simulasi, dasar: source asli)

- Waktu GPU di log dikoreksi: satu tik = 625/384 ns, driver melaporkan 1 ns. Angka lama harus dikali 1,6276.
- Nomor commit ditulis di baris "Build:" pada log.
- Clock: kenaikan bawaan source asli (GPU 307 -> 460,8 MHz, RAM 1331 -> 1600 MHz) dipertahankan sementara. Rencana pemilik:
  optimalkan sampai stabil, lepas kenaikan clock, lalu optimalkan lagi. Jangan menaikkan clock lebih jauh. Resolusi tetap 1,5.

### Hasil simulasi gameplay di Mahoroba Village (source asli, resolusi 1,5)

- Pass utama: 345-375 draw, 325-345 ribu indeks, 2,2-2,9 lapis piksel opaque per piksel layar.
- 140-167 dari ~390 draw seluruhnya di luar layar; 200-295 draw tidak menghasilkan piksel (di luar layar atau tertutup).
- `offscreen_cull` (config.ini, bawaan aktif): draw di luar layar tidak dikirim ke renderer. Hanya 15 vertex shader yang posisinya terbukti
  matriks x titik. Terlewati 47-49 draw per frame dari ~455. Uji: 3.123 draw yang ditandai, 0 yang punya piksel; gambar sama dengan sebelumnya.
- Efek ke fps Switch belum diukur. Baris log baru `[luar-layar]` dan `[gpu-biaya]` (waktu, indeks, piksel per shader) dipakai untuk itu.
- Tersisa: draw yang tertutup benda lain, shader terrain/air/bertulang, dan lapisan piksel opaque berulang.

### Log Switch commit 1197455 (desa, GPU ~40 ms/frame) dan perbaikan shader tokoh

- Minimal 14,6 dari 40 ms GPU jatuh ke draw yang vertex shadernya memakai `fetchMemory` (matriks tulang). Contoh `0d34bf8e`: 12,5 ms untuk 25 ribu piksel;
  36 draw di antaranya tanpa piksel sama sekali tetapi memakan 5 ms, jadi biayanya di vertex.
- Sebab: penerjemah shader membaca buffer per kata dengan dua load, geseran, dan cabang (48-108 kata per titik). Sekarang satu load vec4 per baris
  (12-31 per titik). 12 dari 12 shader yang memakainya: 20.000 titik acak, 0 beda bit, 0 kali jatuh ke jalur lama.
- Versi cache tetap 18. Hanya shader yang memuat fungsi lama dibuat ulang.
- Layar hitam setelah loading pada log itu: cache versi 20 (dari cabang optimasi-cpu) ditolak, ~180 shader dibuat ulang.
- Sentakan 250-300 ms tiap ~602 frame berasal dari penulisan `[gpu-biaya]` baris demi baris ke SD; sekarang ditulis sekali.
- Efek ke fps Switch belum diukur.

### Layar hitam setelah loading

- Simulasi per frame (`SIM_TERANG=<detik>`): layar hitam bawaan game di peralihan ke desa hanya 4 frame. Sisanya frame pertama desa yang macet.
- Log Switch pembukaan kedua (cache lengkap, commit 1197455): satu frame 597 ms; frame yang sama di simulasi membuat 18 pipeline.
- Tiap pipeline menulis lalu menghapus `vk_pending.txt` di SD walau sudah tersimpan di cache. Sekarang hanya untuk pipeline yang belum pernah selesai dibuat
  atau yang shadernya baru dibuat ulang. Perlindungan daftar hitam untuk pipeline baru tetap ada.
- Berkas shader disiapkan di sela frame logo dan menu (`pra-kompilasi selesai di latar`), bukan dibaca dari SD saat masuk peta.
- LONJAKAN hanya mencetak satu dari sentakan yang berdekatan. Jumlah sebenarnya sekarang ada di baris `[lonjakan]`, dengan rincian pipeline/shader/tekstur.
- Biaya tulis SD per pipeline tidak bisa diukur di simulasi; efeknya di Switch belum terbukti.

### Log Switch commit 29e3af0

- GPU di desa ~40 -> 21,6-25,3 ms/frame; `0d34bf8e` 12,5 -> 1,5 ms; fps 26,3-29,6 (batas game 30). Pipeline dari cache: 18 buah dalam 597 ms -> 20 buah dalam 6 ms.
- Video pembukaan lain (tidak sama dengan sesi log): layar hitam 20,7 detik. Paling mungkin pembukaan pertama, saat 12 shader tokoh dikompilasi ulang.
  Shader terbitan 15e0b09 memang lebih berat dikompilasi daripada aslinya (instruksi 1,2-1,5x, blok cabang >2x) karena jalur cadangan disalin ke tiap pembacaan.
  Sekarang jalur itu dibuang untuk 12 shader yang terbukti tidak memakainya: blok 204 -> 60, instruksi 9013 -> 6613 (`241883a0`: 8991 -> 6591).
  Uji ulang termasuk indeks di luar batas buffer: 0 beda.
- Sentakan 80-99 ms saat keliling: ~50 ms di pemuatan belasan tekstur. Bukan alokasi blok memori GPU (simulasi: 0 alokasi di desa). Sebab belum diketahui;
  baris `[tekstur-lambat]` dan `alokasi=` di `[lonjakan]` mencatatnya.

### Sentakan saat tekstur dimuat (log 29e3af0 kedua)

- ~30 sentakan 80-160 ms, 40-100 ms di antaranya di pemuatan tekstur kecil (satu tekstur pun bisa 39 ms). Di simulasi satu-satunya tekstur lambat di desa
  adalah 512x512 PVRTC-II 2bpp, format yang tidak didukung GPU Switch sehingga diurai di CPU.
- Pengurai asli mengurai tiap blok empat kali dan mengosongkan dua tabel 16x8 untuk tiap 8x4 piksel. Versi baru: hasil identik bit per bit
  (1.092 tekstur acak, `sim/uji/uji_pvrt.cpp`), 6,6 -> 1,6 ms di PC dengan geseran vektor per kanal (NEON memilikinya). Waktu di Switch belum diukur.
- Freeze 0,9 detik di pertempuran: kompilasi 2 pipeline shader tokoh `4621e882` versi berat (3,2 detik). Sudah diringankan di c62d53c.
- `perf_report=true` sendiri membuat sentakan 80-150 ms tiap 600 frame (menulis laporan). Untuk main biasa: false.
- Di pertempuran fps 24-27 dengan GPU sibuk ~25 dari ~40 ms dan thread game tidak menunggu slot layar: batasnya kini ada di CPU, belum diselidiki.
