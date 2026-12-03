# Format LINKDATA (temuan sementara)

Sumber: laporan `toukiden2_idx_validation.txt` dan `toukiden2_idx_sample_probe.txt`.

## LINKDATA.IDX
438.784 byte = 13.712 record x 32 byte:
`u64 offset, u64 ukuran_asli, u64 ukuran_tersimpan, u64 flag_kompresi`.
Offset berikutnya = offset + ukuran_tersimpan, dibulatkan ke 16 byte
(konsisten pada record yang diperiksa manual; belum diuji pada semua record).

## Record terkompresi (flag = 1)
`u32 ukuran_blok, u32 jumlah_blok, u32 ukuran_asli, u32 ukuran_blok_kompres[n]`,
header dan tiap blok dibulatkan ke 128 byte.

Terverifikasi secara hitungan pada record 0, 1, 2, 5, 13, 16: total hasil hitung
sama persis dengan ukuran_tersimpan. Record 15 cocok pada header (sampel terpotong).

**Kompresi blok:** tiap blok = `u32 panjang` + stream zlib.

Blok yang panjangnya sama dengan ukuran asli diperlakukan sebagai blok mentah
(disimpulkan dari kecocokan ukuran; isinya belum divalidasi per format).

## Hasil uji pada dump asli (2026-12-03, `--limit 0`)
13.712 record IDX, 12.561 tidak kosong:
- 4.615 mentah, 7.934 terkompresi, 12 dilewati (> 16 MiB, belum diuji)
- 7.934/7.934 record terkompresi menghasilkan ukuran sesuai, 0 gagal
- 10.825 blok zlib, 325 blok mentah (dugaan)

| Magic | Perkiraan isi | Jumlah |
|---|---|---|
| `GT1G` | tekstur G1T | 2.892 |
| `_M1G` | model G1M | 2.544 |
| `_A2G` | animasi G2A | 294 |
| `SARG`, `MDLK`, `STEP` | belum diverifikasi | 103 masing-masing |
| `LHSK` | belum diverifikasi | 61 |

## Tipe data yang terlihat
- `GXP\0` (record 6, 7, 8): shader PS Vita yang sudah dikompilasi. Tidak bisa
  dipakai langsung oleh GPU Switch.
- `4c 14 ..` : kelompok tabel data, fungsi belum diketahui.
- `BGM.g1l` diawali `_L1G0000`: kontainer audio.

## Executable
`eboot.bin` diawali `SCE\0` (kontainer SELF), bukan ELF polos.
Isi kode belum dianalisis.

## Tekstur G1T (2026-12-03)
2.892 file, 13.369 tekstur, semuanya terbaca (`SCRIPTS/g1t_inventory.py`; versi 0600/0500, platform 0x6).

| Format | Jumlah | Keterangan |
|---|---|---|
| 0x10 | 4.829 | DXT1 swizzled (sesuai `gust_tools`) |
| 0x18 | 3.777 | 8 bit/px, tiled 32x32 (terbukti visual pada 1 sampel 256x256) |
| 0x51 | 3.123 | PVRTC-II 2 bit/px (terbukti visual pada 1 sampel 256x256) |
| 0x12 | 1.389 | DXT5 swizzled (sesuai `gust_tools`) |
| 0x38 | 245 | belum dipastikan, sebagian besar tanpa data |
| 0x00 | 6 | belum dipastikan, 32 bit/px |

Uji visual: satu tekstur 512x256 dari dump asli, didekode dengan
`SCRIPTS/g1t_preview.py`, tampil utuh (detail wajah, tampak seperti peta
detail/normal; fungsinya dugaan). Urutan swizzle terbukti untuk sampel ini;
format dan ukuran lain belum diuji visual.

### Format 0x18
Byte mentah satu sampel bernilai kecil (sekitar 0-30) dan merata, tidak seperti
blok DXT. Susunan petak 32x32 (urutan baris, linear di dalam petak) menghasilkan
gambar utuh. Arti nilainya (intensitas, indeks palet, atau lainnya) belum diketahui.

### Format 0x51
Dekoder PVRTC (varian II) 2 bit/piksel dengan urutan blok Morton menghasilkan
peta normal yang utuh. Varian PVRTC-I menghasilkan bintik di seluruh gambar.
Masih ada sedikit bintik di tepi; dugaan: mode hard-transition belum diterapkan.

## Model G1M (2026-12-03)
2.544 file, semua strukturnya terbaca (`SCRIPTS/g1m_inventory.py`, 0 gagal).
Versi `0037` (byte `6300`), platform `NGP`; chunk G1MF, G1MS, G1MM, G1MG, EXTR.
Total 1.640.772 vertex, 4.047.058 index (16 bit), 3.465 vertex buffer.

| Stride | Jumlah buffer |
|---|---|
| 68 | 3.125 |
| 52 | 328 |
| 36 | 9 |
| 48 | 3 |

Atribut (semantik/tipe): 0 posisi float3, 3 normal float3, 5 UV float2,
1 bobot float4, 2 indeks tulang ubyte4, 6 tangen float4, 10 warna (9 buffer).
Nama semantik mengikuti konvensi G1M yang umum, belum diuji satu per satu.

Uji visual: satu model (armor bagian bawah) tampil utuh dengan
`SCRIPTS/g1m_preview.py`, jadi posisi, submesh, dan index terbukti untuk sampel ini.
Belum diuji: UV/tekstur, tulang, animasi, dan model lain.
