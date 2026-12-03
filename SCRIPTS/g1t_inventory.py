#!/usr/bin/env python3
"""Inventaris tekstur G1T (magic GT1G) tingkat atas di LINKDATA.

Hanya metadata; tidak menulis gambar. Tata letak header adalah HIPOTESIS:
GT1G, versi[4], u32 ukuran, u32 offset_tabel, u32 jumlah, u32 platform;
tabel = u32 offset relatif[jumlah]; header tekstur 8 byte:
u8 mip<<4, u8 format, u8 log2(lebar | tinggi<<4), ..., flag ekstra di byte ke-8
(jika ada, u32 panjang header tambahan menyusul).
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


def read_record(f, off, unpacked, stored, flag):
    f.seek(off)
    raw = f.read(stored)
    if not flag:
        return raw
    blocks = parse_compressed(raw, unpacked)
    if blocks is None:
        return None
    split, done, parts = struct.unpack_from("<I", raw)[0], 0, []
    for b in blocks:
        name, out = decode_block(b)
        if name is None:
            if len(b) != min(split, unpacked - done):
                return None
            out = b
        parts.append(out)
        done += len(out)
    return b"".join(parts)


def textures(d):
    """Hasilkan (versi, platform, header, ukuran_data) per tekstur."""
    size, table, count, platform = struct.unpack_from("<4I", d, 8)
    if size > len(d) or count > 4096 or table + 4 * count > size:
        raise ValueError("header G1T tidak cocok")
    offs = [table + o for o in struct.unpack_from("<%dI" % count, d, table)]
    for start, end in zip(offs, offs[1:] + [size]):
        head = d[start:start + 8]
        if len(head) != 8 or end > size or end < start + 8:
            raise ValueError("offset tekstur tidak cocok")
        skip = 8
        if head[7] >> 4:
            skip += struct.unpack_from("<I", d, start + 8)[0]
        yield d[4:8].decode("ascii", "replace"), platform, head, end - start - skip


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("sumber", help="file ZIP atau folder game")
    args = ap.parse_args()
    stats = collections.Counter()
    groups = collections.Counter()
    shapes = collections.defaultdict(collections.Counter)
    opener = Folder if os.path.isdir(args.sumber) else zipfile.ZipFile
    with opener(args.sumber) as z:
        idx = z.read(find(z, "LINKDATA.IDX"))
        recs = sorted((r, i) for i, r in enumerate(struct.iter_unpack("<4Q", idx))
                      if r[2] and r[2] <= 16 << 20)
        with z.open(find(z, "LINKDATA.BIN")) as f:
            for (off, unpacked, stored, flag), i in recs:
                d = read_record(f, off, unpacked, stored, flag)
                if d is None or d[:4] != b"GT1G":
                    continue
                stats["file_g1t"] += 1
                try:
                    found = list(textures(d))
                except (ValueError, struct.error):
                    stats["gagal_dibaca"] += 1
                    continue
                for ver, platform, head, n in found:
                    w, h = 1 << (head[2] & 15), 1 << (head[2] >> 4)
                    fmt, mip = head[1], head[0] >> 4
                    stats["tekstur"] += 1
                    groups[(ver, platform, fmt)] += 1
                    shapes[(ver, platform, fmt)][
                        (w, h, mip, n, head.hex())] += 1
    for k, v in sorted(stats.items()):
        print("%s: %d" % (k, v))
    for key, total in groups.most_common():
        print("\nversi=%s platform=0x%x format=0x%02x jumlah=%d" % (key + (total,)))
        for (w, h, mip, n, hx), c in shapes[key].most_common(6):
            print("  %dx%d mip=%d data=%d bit/px=%.2f header=%s x%d"
                  % (w, h, mip, n, n * 8 / (w * h), hx, c))


if __name__ == "__main__":
    main()
