#!/usr/bin/env python3
"""Gambar satu model G1M ke PNG (tampak depan dan samping), opsional OBJ.

HIPOTESIS tata letak: seksi 0x10008 = submesh 14 x u32 (ke-2 = vertex buffer,
ke-8 = index buffer, ke-10 = primitif 3 daftar / 4 strip, ke-13 = index awal,
ke-14 = jumlah index). Posisi = semantik 0 tipe float3.
Untuk pemeriksaan pribadi. Jangan unggah PNG/OBJ hasilnya.
"""
import argparse
import math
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


def layouts(s, n):
    pos, out = 0, []
    for _ in range(n):
        k = struct.unpack_from("<I", s, pos)[0]
        bufs = struct.unpack_from("<%dI" % k, s, pos + 4)
        pos += 4 + 4 * k
        m = struct.unpack_from("<I", s, pos)[0]
        pos += 4
        attrs = [struct.unpack_from("<2H4B", s, pos + 8 * i) for i in range(m)]
        pos += 8 * m
        out.append((bufs, attrs))
    return out


def buffers(sec, kind):
    """Kembalikan daftar data mentah vertex (stride, n, data) atau index."""
    n, s = sec[kind]
    for hdr in ((16, 12) if kind == 0x10004 else (12, 8)):
        pos, out = 0, []
        for _ in range(n):
            if pos + hdr > len(s):
                break
            if kind == 0x10004:
                _, stride, count = struct.unpack_from("<3I", s, pos)
                size = stride * count
                item = (stride, count, s[pos + hdr:pos + hdr + size])
            else:
                count, bits = struct.unpack_from("<2I", s, pos)
                if bits not in (16, 32):
                    break
                size = align(count * bits // 8, 4)
                item = struct.unpack_from(
                    "<%d%s" % (count, "H" if bits == 16 else "I"), s, pos + hdr)
            pos += hdr + size
            out.append(item)
        if pos == len(s) and len(out) == n:
            return out
    raise ValueError("buffer")


def mesh(d):
    """Gabungkan semua submesh menjadi (titik, segitiga)."""
    g = [data for magic, _, data in chunks(d) if magic == "GM1G"][0]
    sec = {kind: (n, s) for kind, n, s in sections(g)}
    vbs, ibs = buffers(sec, 0x10004), buffers(sec, 0x10007)
    lay = layouts(sec[0x10005][1], sec[0x10005][0])
    n, s = sec[0x10008]
    if len(s) != n * 56:
        raise ValueError("ukuran submesh tidak cocok")
    points, tris, base, done = [], [], {}, set()
    for i in range(n):
        v = struct.unpack_from("<14I", s, i * 56)
        vb, ib, prim, start, count = v[1], v[7], v[9], v[12], v[13]
        if (vb, ib, start, count) in done:
            continue
        done.add((vb, ib, start, count))
        if vb not in base:
            bufs, attrs = lay[vb]
            slot, offset = [(a[0], a[1]) for a in attrs
                            if a[4] == 0 and a[2] == 2][0]
            stride, total, data = vbs[bufs[slot]]
            base[vb] = (len(points), total)
            points += [struct.unpack_from("<3f", data, j * stride + offset)
                       for j in range(total)]
        first, total = base[vb]
        idx = ibs[ib][start:start + count]
        if len(idx) != count or (idx and max(idx) >= total):
            raise ValueError("index di luar batas")
        step = 3 if prim == 3 else 1
        for j in range(0, count - 2, step):
            a, b, c = idx[j:j + 3]
            if prim == 4 and j & 1:
                a, b = b, a
            if a != b and b != c and a != c:
                tris.append((first + a, first + b, first + c))
    if not tris:
        raise ValueError("tidak ada segitiga")
    return points, tris


def render(points, tris, size=512):
    """Dua tampilan ortografik (depan X-Y, samping Z-Y) dengan z-buffer."""
    used = {i for t in tris for i in t}
    lo = [min(points[i][k] for i in used) for k in range(3)]
    hi = [max(points[i][k] for i in used) for k in range(3)]
    mid = [(a + b) / 2 for a, b in zip(lo, hi)]
    scale = (size - 16) / (max(b - a for a, b in zip(lo, hi)) or 1)
    img = bytearray(bytes((32, 32, 48, 255)) * (size * 2 * size))
    for view, (u, w) in enumerate(((0, 2), (2, 0))):
        depth = [-1e30] * (size * size)
        for t in tris:
            p = [((points[i][u] - mid[u]) * scale + size / 2,
                  size / 2 - (points[i][1] - mid[1]) * scale,
                  points[i][w] * scale) for i in t]
            (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = p
            area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
            if not area:
                continue
            ax, ay, az = x1 - x0, y1 - y0, z1 - z0
            bx, by, bz = x2 - x0, y2 - y0, z2 - z0
            nx, ny, nz = ay * bz - az * by, az * bx - ax * bz, area
            light = abs(nz) / (math.sqrt(nx * nx + ny * ny + nz * nz) or 1)
            shade = int(50 + 200 * light)
            for y in range(max(0, int(min(y0, y1, y2))),
                           min(size, int(max(y0, y1, y2)) + 1)):
                for x in range(max(0, int(min(x0, x1, x2))),
                               min(size, int(max(x0, x1, x2)) + 1)):
                    px, py = x + 0.5, y + 0.5
                    a = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) / area
                    b = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) / area
                    c = 1 - a - b
                    if a < 0 or b < 0 or c < 0:
                        continue
                    z = a * z0 + b * z1 + c * z2
                    if z > depth[y * size + x]:
                        depth[y * size + x] = z
                        o = (y * size * 2 + view * size + x) * 4
                        img[o:o + 3] = bytes((shade,) * 3)
    return size * 2, size, bytes(img)


def write_png(path, w, h, rgba):
    def chunk(tag, d):
        return (struct.pack(">I", len(d)) + tag + d
                + struct.pack(">I", zlib.crc32(tag + d)))
    rows = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("sumber", help="file ZIP atau folder game")
    ap.add_argument("keluaran", help="file PNG tujuan")
    ap.add_argument("--nomor", type=int, default=0, help="model ke-N yang cocok")
    ap.add_argument("--min", type=int, default=2000, help="minimum segitiga")
    ap.add_argument("--obj", help="simpan juga sebagai OBJ")
    args = ap.parse_args()
    seen = bad = 0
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
                try:
                    points, tris = mesh(d)
                except (ValueError, KeyError, IndexError, struct.error) as e:
                    bad += 1
                    if bad <= 5:
                        print("record %d dilewati: %r" % (i, e))
                    continue
                if len(tris) < args.min:
                    continue
                if seen == args.nomor:
                    write_png(args.keluaran, *render(points, tris))
                    if args.obj:
                        with open(args.obj, "w") as out:
                            out.writelines("v %f %f %f\n" % p for p in points)
                            out.writelines("f %d %d %d\n" % tuple(
                                k + 1 for k in t) for t in tris)
                    print("record %d: %d titik, %d segitiga, dilewati %d -> %s"
                          % (i, len(points), len(tris), bad, args.keluaran))
                    return
                seen += 1
    raise SystemExit("Model tidak ditemukan (cocok %d, gagal %d)" % (seen, bad))


if __name__ == "__main__":
    main()
