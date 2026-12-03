#!/usr/bin/env python3
"""Potongan LINKDATA.BIN tahap 3 (jangan diunggah ke repository). Hasil: data4.zip di folder Download."""
import os, sys, zipfile

RANGES = [(127606448, 16440), (191447440, 173428), (191702928, 575880), (192361168, 420806), (192947984, 180352), (193209360, 2048), (197243024, 47616), (239604112, 2048), (243345040, 2048), (245749648, 2048), (253176496, 2048), (253273264, 2048), (253370032, 2048), (253466800, 2048), (253561008, 2048), (253655216, 2048), (253749424, 2048), (253881648, 2048), (262149680, 2048), (262225328, 2048), (343751088, 2048), (345635760, 2048), (346512560, 2048), (348372368, 768), (349489456, 4096), (721099200, 772), (721720704, 37924), (730506336, 4279772), (793751248, 84), (794310944, 84), (1680457392, 2048)]
root = sys.argv[1] if len(sys.argv) > 1 else "/storage/emulated/0/ATOUKIDEN/PCSE00940"
path = None
for d, _, files in os.walk(root):
    for f in files:
        if f.upper() == "LINKDATA.BIN":
            path = os.path.join(d, f)
if not path:
    sys.exit("LINKDATA.BIN tidak ditemukan di " + root)
with zipfile.ZipFile("/storage/emulated/0/Download/data4.zip", "w", zipfile.ZIP_DEFLATED) as z, open(path, "rb") as h:
    for off, size in RANGES:
        h.seek(off)
        z.writestr(f"off_{off}", h.read(size))
print("SELESAI: data4.zip di folder Download")
