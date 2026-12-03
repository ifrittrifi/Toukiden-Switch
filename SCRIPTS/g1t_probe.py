#!/usr/bin/env python3
"""Uji beberapa tafsiran untuk format tekstur G1T 8 bit/piksel (mis. 0x18).

Hasil: satu PNG berisi 6 panel (3 kolom x 2 baris):
  1 warna DXT5    2 alpha DXT5    3 warna DXT3
  4 alpha DXT3    5 abu 8-bit swizzled    6 abu 8-bit linear
Untuk pemeriksaan pribadi. Jangan unggah PNG hasilnya.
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


def morton_blocks(bw, bh):
    """Urutan blok tersimpan -> (x, y). Bit y di posisi terendah."""
    def key(p):
        x, y = p
        k = shift = 0
        for bit in range(16):
            if (1 << bit) < bh:
                k |= ((y >> bit) & 1) << shift
                shift += 1
            if (1 << bit) < bw:
                k |= ((x >> bit) & 1) << shift
                shift += 1
        return k
    return sorted(((x, y) for y in range(bh) for x in range(bw)), key=key)


def rgb565(v):
    r, g, b = v >> 11, (v >> 5) & 63, v & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def colors(block, dxt1):
    c0, c1, bits = struct.unpack("<HHI", block)
    a, b = rgb565(c0), rgb565(c1)
    pal = [a + (255,), b + (255,)]
    if c0 > c1 or not dxt1:
        pal += [tuple((2 * p + q) // 3 for p, q in zip(a, b)) + (255,),
                tuple((p + 2 * q) // 3 for p, q in zip(a, b)) + (255,)]
    else:
        pal += [tuple((p + q) // 2 for p, q in zip(a, b)) + (255,), (0, 0, 0, 0)]
    return [pal[(bits >> (2 * i)) & 3] for i in range(16)]


def alphas(block):
    a0, a1 = block[0], block[1]
    if a0 > a1:
        pal = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
    else:
        pal = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
    bits = int.from_bytes(block[2:8], "little")
    return [pal[(bits >> (3 * i)) & 7] for i in range(16)]


def decode(data, w, h, dxt5):
    size = 16 if dxt5 else 8
    img = bytearray(w * h * 4)
    for n, (bx, by) in enumerate(morton_blocks(w // 4, h // 4)):
        block = data[n * size:(n + 1) * size]
        px = colors(block[-8:], not dxt5)
        if dxt5:
            px = [c[:3] + (a,) for c, a in zip(px, alphas(block))]
        for i, c in enumerate(px):
            p = ((by * 4 + i // 4) * w + bx * 4 + i % 4) * 4
            img[p:p + 4] = bytes(c)
    return bytes(img)


def write_png(path, w, h, rgba):
    def chunk(tag, d):
        return (struct.pack(">I", len(d)) + tag + d
                + struct.pack(">I", zlib.crc32(tag + d)))
    rows = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def candidates(d, want):
    size, table, count, _ = struct.unpack_from("<4I", d, 8)
    offs = struct.unpack_from("<%dI" % count, d, table)
    for o, (_, _, head, n) in zip(offs, textures(d)):
        w, h = 1 << (head[2] & 15), 1 << (head[2] >> 4)
        if head[1] == want and n >= w * h:
            start = table + o + 8
            if head[7] >> 4:
                start += struct.unpack_from("<I", d, start)[0]
            yield w, h, d[start:start + w * h]


def gray(values):
    return b"".join(bytes((v, v, v, 255)) for v in values)


def opaque(rgba):
    out = bytearray(rgba)
    out[3::4] = b"\xff" * (len(out) // 4)
    return bytes(out)


def dxt3(data, w, h):
    color = bytearray(w * h * 4)
    alpha = bytearray(w * h)
    for n, (bx, by) in enumerate(morton_blocks(w // 4, h // 4)):
        block = data[n * 16:(n + 1) * 16]
        bits = int.from_bytes(block[:8], "little")
        for i, c in enumerate(colors(block[8:], False)):
            p = (by * 4 + i // 4) * w + bx * 4 + i % 4
            color[p * 4:p * 4 + 4] = bytes(c)
            alpha[p] = ((bits >> (4 * i)) & 15) * 17
    return bytes(color), gray(alpha)


def panels(data, w, h):
    five = decode(data, w, h, True)
    swz = bytearray(w * h)
    for n, (x, y) in enumerate(morton_blocks(w, h)):
        swz[y * w + x] = data[n]
    three, three_a = dxt3(data, w, h)
    return [opaque(five), gray(five[3::4]), three, three_a, gray(swz), gray(data)]


def sheet(images, w, h, gap=8):
    sw, sh = w * 3 + gap * 2, h * 2 + gap
    out = bytearray(bytes((255, 0, 0, 255)) * (sw * sh))
    for k, img in enumerate(images):
        ox, oy = (k % 3) * (w + gap), (k // 3) * (h + gap)
        for y in range(h):
            p = ((oy + y) * sw + ox) * 4
            out[p:p + w * 4] = img[y * w * 4:(y + 1) * w * 4]
    return sw, sh, bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("sumber", help="file ZIP atau folder game")
    ap.add_argument("keluaran", help="file PNG tujuan")
    ap.add_argument("--format", type=lambda v: int(v, 0), default=0x18)
    ap.add_argument("--nomor", type=int, default=0)
    ap.add_argument("--min", type=int, default=256)
    args = ap.parse_args()
    seen = 0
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
                try:
                    found = list(candidates(d, args.format))
                except (ValueError, struct.error):
                    continue
                for w, h, data in found:
                    if min(w, h) < args.min:
                        continue
                    if seen == args.nomor:
                        write_png(args.keluaran,
                                  *sheet(panels(data, w, h), w, h))
                        print("record %d, format 0x%02x, %dx%d -> %s"
                              % (i, args.format, w, h, args.keluaran))
                        return
                    seen += 1
    raise SystemExit("Tekstur tidak ditemukan (ada %d yang cocok)" % seen)


if __name__ == "__main__":
    main()
