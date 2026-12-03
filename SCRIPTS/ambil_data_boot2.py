#!/usr/bin/env python3
"""Ambil potongan LINKDATA.BIN yang dibaca game saat boot (jangan diunggah ke repository).
Hasil: potongan_1.zip, potongan_2.zip, ... di folder Download (maks. 25 MB per berkas)."""
import os, sys, zipfile

RANGES = []
root = sys.argv[1] if len(sys.argv) > 1 else "/storage/emulated/0/ATOUKIDEN/PCSE00940"
path = None
for d, _, files in os.walk(root):
    for f in files:
        if f.upper() == "LINKDATA.BIN":
            path = os.path.join(d, f)
if not path:
    sys.exit("LINKDATA.BIN tidak ditemukan di " + root)

PART = 25_000_000
n, used, z = 0, PART, None
with open(path, "rb") as h:
    for off, size in RANGES:
        while size:
            if used >= PART:
                if z:
                    z.close()
                n, used = n + 1, 0
                z = zipfile.ZipFile(f"/storage/emulated/0/Download/potongan_{n}.zip", "w", zipfile.ZIP_DEFLATED)
            take = min(size, PART - used)
            h.seek(off)
            z.writestr(f"off_{off}", h.read(take))
            off, size, used = off + take, size - take, used + take
z.close()
print("SELESAI:", n, "berkas potongan_*.zip di folder Download")
