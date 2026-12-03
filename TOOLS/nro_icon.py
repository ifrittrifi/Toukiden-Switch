#!/usr/bin/env python3
"""Pasang ikon ke NRO tanpa membangun ulang. Berkas JPEG disalin apa adanya (tanpa kompres ulang).
Pakai: python3 nro_icon.py <game.nro> <ikon.jpg 256x256> [hasil.nro]"""
import os, struct, sys

def pasang(nro, jpg):
    if nro[0x10:0x14] != b"NRO0":
        raise SystemExit("bukan berkas NRO")
    if jpg[:2] != b"\xff\xd8":
        raise SystemExit("ikon harus berkas JPEG")
    size = struct.unpack_from("<I", nro, 0x18)[0]
    aset = nro[size:]
    parts = [b"", b"", b""]  # ikon, nacp, romfs
    if aset[:4] == b"ASET":
        for i in range(3):
            off, n = struct.unpack_from("<QQ", aset, 8 + 16 * i)
            if off + n > len(aset):
                raise SystemExit("NRO terpotong; unduh ulang")
            parts[i] = aset[off:off + n] if n else b""
    parts[0] = jpg
    head, pos = struct.pack("<4sI", b"ASET", 0), 0x38
    for p in parts:
        head += struct.pack("<QQ", pos if p else 0, len(p))
        pos += len(p)
    return nro[:size] + head + b"".join(parts)

if __name__ == "__main__":
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    src, icon = sys.argv[1], sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else src
    with open(src, "rb") as f, open(icon, "rb") as g:
        data = pasang(f.read(), g.read())
    with open(out + ".tmp", "wb") as f:
        f.write(data)
    os.replace(out + ".tmp", out)
    print("ikon terpasang:", out)
