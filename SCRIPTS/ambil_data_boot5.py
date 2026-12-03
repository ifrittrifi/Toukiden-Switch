#!/usr/bin/env python3
"""Potongan LINKDATA.BIN tahap 4 (jangan diunggah ke repository). Hasil: data5.zip di folder Download."""
import os, sys, zipfile

RANGES = [(721101284, 186896), (723581984, 6656), (794262792, 40156), (799072444, 4), (799582412, 4), (799862940, 8000), (800157916, 4), (1680486576, 1039360)]
root = sys.argv[1] if len(sys.argv) > 1 else "/storage/emulated/0/ATOUKIDEN/PCSE00940"
path = None
for d, _, files in os.walk(root):
    for f in files:
        if f.upper() == "LINKDATA.BIN":
            path = os.path.join(d, f)
if not path:
    sys.exit("LINKDATA.BIN tidak ditemukan di " + root)
with zipfile.ZipFile("/storage/emulated/0/Download/data5.zip", "w", zipfile.ZIP_DEFLATED) as z, open(path, "rb") as h:
    for off, size in RANGES:
        h.seek(off)
        z.writestr(f"off_{off}", h.read(size))
print("SELESAI: data5.zip di folder Download")
