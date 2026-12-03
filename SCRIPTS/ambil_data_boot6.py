#!/usr/bin/env python3
"""Potongan LINKDATA.BIN tahap 5 (jangan diunggah ke repository). Hasil: data6.zip di folder Download."""
import os, sys, zipfile

RANGES = [(192949264, 1080704), (197028496, 1084160), (252916400, 1836672), (261965232, 1119488), (720837828, 1238832), (1680197296, 1075712)]
root = sys.argv[1] if len(sys.argv) > 1 else "/storage/emulated/0/ATOUKIDEN/PCSE00940"
path = None
for d, _, files in os.walk(root):
    for f in files:
        if f.upper() == "LINKDATA.BIN":
            path = os.path.join(d, f)
if not path:
    sys.exit("LINKDATA.BIN tidak ditemukan di " + root)
with zipfile.ZipFile("/storage/emulated/0/Download/data6.zip", "w", zipfile.ZIP_DEFLATED) as z, open(path, "rb") as h:
    for off, size in RANGES:
        h.seek(off)
        z.writestr(f"off_{off}", h.read(size))
print("SELESAI: data6.zip di folder Download")
