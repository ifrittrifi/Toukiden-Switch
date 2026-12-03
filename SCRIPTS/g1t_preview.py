#!/usr/bin/env python3
"""Pratinjau satu tekstur G1T Vita ke PNG.

0x10 = DXT1 swizzled, 0x12 = DXT5 swizzled,
0x18 = 8 bit/piksel, tiled 32x32 (ditampilkan abu-abu, kontras dinaikkan),
0x51 = PVRTC-II 2 bit/piksel (mode hard-transition belum diterapkan).

Untuk pemeriksaan pribadi. Jangan unggah PNG hasilnya (aset berhak cipta).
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


def untile8(data, w, h):
    """8 bit/piksel, petak 32x32 berurutan per baris, linear di dalam petak."""
    out = bytearray(w * h)
    for t in range(w * h // 1024):
        ty, tx = divmod(t, w // 32)
        for y in range(32):
            p = (ty * 32 + y) * w + tx * 32
            out[p:p + 32] = data[t * 1024 + y * 32:t * 1024 + y * 32 + 32]
    top = max(out) or 1
    return b"".join(bytes((v * 255 // top,) * 3 + (255,)) for v in out)


def pvr_a(c,op):
    if op:
        r,g,b=(c>>10)&31,(c>>5)&31,(c>>1)&15; return (r,g,b<<1|b>>3,15)
    a,r,g,b=(c>>12)&7,(c>>8)&15,(c>>4)&15,(c>>1)&7
    return (r<<1|r>>3,g<<1|g>>3,b<<2|b>>1,a<<1)
def pvr_b(c,op):
    if op: return ((c>>10)&31,(c>>5)&31,c&31,15)
    a,r,g,b=(c>>12)&7,(c>>8)&15,(c>>4)&15,c&15
    return (r<<1|r>>3,g<<1|g>>3,b<<1|b>>3,a<<1|1)
def pvr2(data,w,h):
    """PVRTC-II 2 bit/piksel. Mode hard-transition BELUM diterapkan."""
    bw,bh=w//8,h//4;A={};B={};mod=[[0]*w for _ in range(h)];typ=[[0]*w for _ in range(h)]
    for n,(bx,by) in enumerate(morton_blocks(bw,bh)):
        bits,col=struct.unpack_from('<II',data,n*8)
        A[bx,by]=pvr_a(col&0xffff,col>>31);B[bx,by]=pvr_b((col>>16)&0x7fff,col>>31)
        t=0
        if col&1:
            t=1
            if bits&1:
                t=3 if bits&(1<<20) else 2
                bits = bits|(1<<20) if bits&(1<<21) else bits&~(1<<20)
            bits = bits|1 if bits&2 else bits&~1
        for y in range(4):
            for x in range(8):
                X,Y=bx*8+x,by*4+y
                if not col&1:
                    mod[Y][X]=8 if bits&1 else 0;bits>>=1
                elif not (x^y)&1:
                    mod[Y][X]=(0,3,5,8)[bits&3];bits>>=2
                else: typ[Y][X]=t
    out=bytearray(w*h*4)
    for y in range(h):
        for x in range(w):
            v=mod[y][x];t=typ[y][x]
            if t:
                l,r,u,d=mod[y][(x-1)%w],mod[y][(x+1)%w],mod[(y-1)%h][x],mod[(y+1)%h][x]
                v=(l+r+u+d+2)//4 if t==1 else (l+r+1)//2 if t==2 else (u+d+1)//2
            gx,gy=x-4,y-2;x0,y0=gx//8,gy//4;fx,fy=gx-x0*8,gy-y0*4
            def up(T):
                q=[T[(x0+i)%bw,(y0+j)%bh] for j in (0,1) for i in (0,1)]
                return [(q[0][k]*(8-fx)*(4-fy)+q[1][k]*fx*(4-fy)+q[2][k]*(8-fx)*fy+q[3][k]*fx*fy)/32 for k in range(4)]
            a,b=up(A),up(B)
            for k in range(4):
                c=(a[k]*(8-v)+b[k]*v)/8
                out[y*w*4+x*4+k]=int(c*255/(31 if k<3 else 15)+.5)
    return bytes(out)


def write_png(path, w, h, rgba):
    def chunk(tag, d):
        return (struct.pack(">I", len(d)) + tag + d
                + struct.pack(">I", zlib.crc32(tag + d)))
    rows = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def candidates(d):
    """(format, lebar, tinggi, data_mip0) untuk format yang didukung."""
    size, table, count, _ = struct.unpack_from("<4I", d, 8)
    offs = struct.unpack_from("<%dI" % count, d, table)
    for o, (_, _, head, n) in zip(offs, textures(d)):
        fmt = head[1]
        w, h = 1 << (head[2] & 15), 1 << (head[2] >> 4)
        need = w * h // {0x10: 2, 0x51: 4}.get(fmt, 1)
        if (fmt in (0x10, 0x12, 0x18, 0x51) and n >= need
                and (fmt != 0x18 or min(w, h) >= 32)):
            start = table + o + 8
            if head[7] >> 4:
                start += struct.unpack_from("<I", d, start)[0]
            yield fmt, w, h, d[start:start + need]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("sumber", help="file ZIP atau folder game")
    ap.add_argument("keluaran", help="file PNG tujuan")
    ap.add_argument("--format", type=lambda v: int(v, 0),
                    help="hanya format ini, mis. 0x18")
    ap.add_argument("--nomor", type=int, default=0, help="tekstur ke-N yang cocok")
    ap.add_argument("--min", type=int, default=256, help="sisi minimum (piksel)")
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
                    found = list(candidates(d))
                except (ValueError, struct.error):
                    continue
                for fmt, w, h, data in found:
                    if min(w, h) < args.min or args.format not in (None, fmt):
                        continue
                    if seen == args.nomor:
                        write_png(args.keluaran, w, h,
                                  untile8(data, w, h) if fmt == 0x18
                                  else pvr2(data, w, h) if fmt == 0x51
                                  else decode(data, w, h, fmt == 0x12))
                        print("record %d, format 0x%02x, %dx%d -> %s"
                              % (i, fmt, w, h, args.keluaran))
                        return
                    seen += 1
    raise SystemExit("Tekstur tidak ditemukan (ada %d yang cocok)" % seen)


if __name__ == "__main__":
    main()
