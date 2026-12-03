#!/usr/bin/env python3
"""Potongan LINKDATA.BIN tahap 6 (jangan diunggah ke repository). Hasil: data7.zip di folder Download."""
import os, sys, zipfile

RANGES = [(239344016, 1321088), (243084944, 1314688), (245489552, 1324416), (343490992, 1314432), (345375664, 2188160), (723326496, 1315072), (793489188, 1878404), (798810304, 2404184)]
root = sys.argv[1] if len(sys.argv) > 1 else "/storage/emulated/0/ATOUKIDEN/PCSE00940"
path = None
for d, _, files in os.walk(root):
    for f in files:
        if f.upper() == "LINKDATA.BIN":
            path = os.path.join(d, f)
if not path:
    sys.exit("LINKDATA.BIN tidak ditemukan di " + root)
with zipfile.ZipFile("/storage/emulated/0/Download/data7.zip", "w", zipfile.ZIP_DEFLATED) as z, open(path, "rb") as h:
    for off, size in RANGES:
        h.seek(off)
        z.writestr(f"off_{off}", h.read(size))
print("SELESAI: data7.zip di folder Download")
