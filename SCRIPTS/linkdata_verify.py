#!/usr/bin/env python3
"""Verifikasi layout LINKDATA.IDX/BIN dari ZIP atau folder yang sudah diekstrak.

Hanya mencetak metadata (jumlah, ukuran, 4 byte magic). Tidak menulis konten game.

IDX : record 32 byte = u64 offset, u64 ukuran_asli, u64 ukuran_tersimpan, u64 flag
BIN : flag=1 -> u32 ukuran_blok, u32 jumlah_blok, u32 ukuran_asli,
      u32 ukuran_tiap_blok[]; header dan tiap blok dibulatkan ke 128 byte.
Blok terkompresi: u32 panjang + zlib (terverifikasi). Blok yang panjangnya sama
dengan ukuran asli diduga disimpan mentah.
"""
import argparse
import collections
import os
import struct
import zipfile
import zlib


def align(x, a=128):
    return (x + a - 1) // a * a


def inflate(data, wbits):
    d = zlib.decompressobj(wbits)
    out = d.decompress(data)
    if not d.eof:
        raise zlib.error("stream tidak lengkap")
    return out


def decode_block(block):
    """Kembalikan (nama_varian, hasil) atau (None, None)."""
    variants = []
    if len(block) > 4:
        n = struct.unpack_from("<I", block)[0]
        if 0 < n <= len(block) - 4:
            variants += [("u32len+zlib", block[4:4 + n], 15),
                         ("u32len+deflate", block[4:4 + n], -15)]
    variants += [("zlib", block, 15), ("deflate", block, -15)]
    for name, data, wbits in variants:
        try:
            return name, inflate(data, wbits)
        except zlib.error:
            pass
    return None, None


def parse_compressed(raw, unpacked):
    """Kembalikan daftar blok, atau None jika layout tidak cocok."""
    if len(raw) < 12:
        return None
    split, count, total = struct.unpack_from("<III", raw)
    if not split or total != unpacked or count != (total + split - 1) // split:
        return None
    if 12 + 4 * count > len(raw):
        return None
    sizes = struct.unpack_from("<%dI" % count, raw, 12)
    pos, blocks = align(12 + 4 * count), []
    for size in sizes:
        if pos + size > len(raw):
            return None
        blocks.append(raw[pos:pos + size])
        pos += align(size)
    return blocks


def block_info(n, count, block, split, unpacked, done):
    """Metadata blok gagal; tidak memuat isi selain 4 byte pertama."""
    expect = min(split, unpacked - done)
    return ("blok %d/%d, panjang=%d, diharapkan=%d, sama=%s, nol_semua=%s, awal=%s"
            % (n + 1, count, len(block), expect, len(block) == expect,
               not any(block), block[:4].hex()))


def find(z, suffix):
    names = [n for n in z.namelist() if n.upper().endswith(suffix)]
    if len(names) != 1:
        raise SystemExit("Entri %s tidak ditemukan / ganda: %s" % (suffix, names))
    return names[0]


class Folder:
    """Antarmuka mirip ZipFile (hanya baca) untuk folder."""

    def __init__(self, root):
        self.root = root

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False

    def namelist(self):
        return [os.path.join(d, n) for d, _, files in os.walk(self.root)
                for n in files]

    def open(self, name):
        return open(name, "rb")

    def read(self, name):
        with self.open(name) as f:
            return f.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("sumber", help="file ZIP atau folder game")
    ap.add_argument("--limit", type=int, default=500,
                    help="jumlah record yang diperiksa (0 = semua)")
    ap.add_argument("--failures", default=30, type=int,
                    help="jumlah kegagalan yang dirinci")
    ap.add_argument("--max-size", type=int, default=16 << 20,
                    help="lewati record lebih besar dari ini (byte)")
    args = ap.parse_args()

    stats = collections.Counter()
    magic = collections.Counter()
    failures = []
    opener = Folder if os.path.isdir(args.sumber) else zipfile.ZipFile
    with opener(args.sumber) as z:
        idx = z.read(find(z, "LINKDATA.IDX"))
        if len(idx) % 32:
            raise SystemExit("Ukuran IDX bukan kelipatan 32")
        records = list(enumerate(struct.iter_unpack("<4Q", idx)))
        todo = [r for r in records if r[1][2]]
        todo.sort(key=lambda r: r[1][0])  # sekali jalan maju: cepat di ZIP
        if args.limit:
            todo = todo[:args.limit]
        with z.open(find(z, "LINKDATA.BIN")) as f:
            for i, (off, unpacked, stored, flag) in todo:
                if stored > args.max_size:
                    stats["dilewati_terlalu_besar"] += 1
                    continue
                f.seek(off)
                raw = f.read(stored)
                if len(raw) != stored:
                    failures.append((i, "terpotong"))
                    continue
                if flag == 0:
                    stats["mentah"] += 1
                    magic[raw[:4].hex()] += 1
                    continue
                blocks = parse_compressed(raw, unpacked)
                if blocks is None:
                    failures.append((i, "header tidak cocok: " + raw[:16].hex()))
                    continue
                stats["header_cocok"] += 1
                parts = []
                split = struct.unpack_from("<I", raw)[0]
                done = 0
                for n, b in enumerate(blocks):
                    name, out = decode_block(b)
                    if name is None and len(b) == min(split, unpacked - done):
                        # Hipotesis: blok disimpan tanpa kompresi.
                        name, out = "mentah_dugaan", b
                    if name is None:
                        failures.append((i, block_info(
                            n, len(blocks), b, split, unpacked, done)))
                        break
                    done += len(out)
                    stats["varian_" + name] += 1
                    parts.append(out)
                else:
                    data = b"".join(parts)
                    if len(data) == unpacked:
                        stats["dekompresi_ok"] += 1
                        magic[data[:4].hex()] += 1
                    else:
                        failures.append((i, "ukuran %d != %d" % (len(data), unpacked)))

    print("Record IDX:", len(records), "| diperiksa:", len(todo))
    for k, v in sorted(stats.items()):
        print("  %s: %d" % (k, v))
    print("\nMagic 4 byte terbanyak:")
    for k, v in magic.most_common(30):
        text = "".join(chr(c) if 32 <= c < 127 else "." for c in bytes.fromhex(k))
        print("  %-8s %-4s %d" % (k, text, v))
    print("\nGagal:", len(failures))
    for i, why in failures[:args.failures]:
        print("  record %d: %s" % (i, why))


if __name__ == "__main__":
    main()
