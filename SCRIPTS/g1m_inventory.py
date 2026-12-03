#!/usr/bin/env python3
"""Inventaris model G1M (magic _M1G) tingkat atas di LINKDATA.

Hanya metadata struktur; tidak mengambil geometri. Tata letak adalah HIPOTESIS:
_M1G, versi[4], u32 ukuran, u32 offset_chunk_pertama, u32 0, u32 jumlah_chunk;
chunk = magic[4], versi[4], u32 ukuran. Chunk GM1G: platform[4], u32, 6 float
(kotak batas), u32 jumlah_seksi; seksi = u32 jenis, u32 ukuran, u32 jumlah.
Seksi 0x10004 = vertex buffer, 0x10005 = atribut, 0x10007 = index buffer.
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


def chunks(d):
    size, pos, _, count = struct.unpack_from("<4I", d, 8)
    if size > len(d) or count > 4096:
        raise ValueError("header")
    for _ in range(count):
        csize = struct.unpack_from("<I", d, pos + 8)[0]
        if csize < 12 or pos + csize > size:
            raise ValueError("chunk")
        yield (d[pos:pos + 4].decode("latin1"),
               d[pos + 4:pos + 8].decode("latin1"), d[pos:pos + csize])
        pos += csize


def sections(g):
    count = struct.unpack_from("<I", g, 44)[0]
    pos = 48
    for _ in range(count):
        kind, size, n = struct.unpack_from("<3I", g, pos)
        if size < 12 or pos + size > len(g):
            raise ValueError("seksi")
        yield kind, n, g[pos + 12:pos + size]
        pos += size


def vertex_buffers(s, n):
    """Coba header 12 atau 16 byte; pilih yang menghabiskan seksi tepat."""
    for hdr in (12, 16):
        pos, out = 0, []
        for _ in range(n):
            if pos + hdr > len(s):
                break
            _, stride, count = struct.unpack_from("<3I", s, pos)
            pos += hdr + stride * count
            out.append((stride, count))
        if pos == len(s) and len(out) == n:
            return hdr, out
    raise ValueError("vertex buffer")


def index_buffers(s, n):
    for hdr in (8, 12):
        pos, out = 0, []
        for _ in range(n):
            if pos + hdr > len(s):
                break
            count, bits = struct.unpack_from("<2I", s, pos)
            if bits not in (8, 16, 32):
                break
            pos += hdr + align(count * bits // 8, 4)
            out.append((bits, count))
        if pos == len(s) and len(out) == n:
            return hdr, out
    raise ValueError("index buffer")


def attributes(s, n):
    pos = 0
    for _ in range(n):
        k = struct.unpack_from("<I", s, pos)[0]
        pos += 4 + 4 * k
        m = struct.unpack_from("<I", s, pos)[0]
        pos += 4
        for _ in range(m):
            _, offset, kind, _, sem, layer = struct.unpack_from("<2H4B", s, pos)
            pos += 8
            yield sem, layer, kind


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("sumber", help="file ZIP atau folder game")
    args = ap.parse_args()
    c = collections.defaultdict(collections.Counter)
    errors = []
    opener = Folder if os.path.isdir(args.sumber) else zipfile.ZipFile
    with opener(args.sumber) as z:
        idx = z.read(find(z, "LINKDATA.IDX"))
        recs = sorted((r, i) for i, r in enumerate(struct.iter_unpack("<4Q", idx))
                      if r[2] and r[2] <= 16 << 20)
        with z.open(find(z, "LINKDATA.BIN")) as f:
            for (off, unpacked, stored, flag), i in recs:
                d = read_record(f, off, unpacked, stored, flag)
                if d is None or d[:4] != b"_M1G":
                    continue
                c["total"]["file_g1m"] += 1
                c["versi file"][d[4:8].decode("latin1")] += 1
                try:
                    for magic, ver, data in chunks(d):
                        c["chunk"]["%s %s" % (magic, ver)] += 1
                        if magic != "GM1G":
                            continue
                        c["platform"][repr(data[12:16])] += 1
                        for kind, n, s in sections(data):
                            c["seksi"]["0x%05x" % kind] += 1
                            if kind == 0x10004:
                                hdr, bufs = vertex_buffers(s, n)
                                c["header vertex"][hdr] += 1
                                for stride, count in bufs:
                                    c["stride vertex"][stride] += 1
                                    c["total"]["vertex"] += count
                            elif kind == 0x10007:
                                hdr, bufs = index_buffers(s, n)
                                c["header index"][hdr] += 1
                                for bits, count in bufs:
                                    c["bit index"][bits] += 1
                                    c["total"]["index"] += count
                            elif kind == 0x10005:
                                for sem, layer, t in attributes(s, n):
                                    c["atribut (semantik, tipe)"][
                                        "sem=%d tipe=0x%02x" % (sem, t)] += 1
                    c["total"]["berhasil_dibaca"] += 1
                except (ValueError, struct.error) as e:
                    errors.append((i, str(e)))
    for name, counter in c.items():
        print("[%s]" % name)
        for k, v in counter.most_common(40):
            print("  %s: %d" % (k, v))
    print("Gagal:", len(errors))
    for i, why in errors[:20]:
        print("  record %d: %s" % (i, why))


if __name__ == "__main__":
    main()
