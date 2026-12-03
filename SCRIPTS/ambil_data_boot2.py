#!/usr/bin/env python3
"""Ambil potongan LINKDATA.BIN yang dibaca game saat boot (jangan diunggah ke repository).
Hasil: potongan_1.zip, potongan_2.zip, ... di folder Download (maks. 25 MB per berkas)."""
import os, sys, zipfile

RANGES = [(34597952, 1604), (41164368, 1604), (42815584, 1604), (49382000, 580), (54105216, 124), (58038352, 1628), (84658976, 892), (91940592, 892), (121045696, 780), (127408912, 252), (127918816, 708), (128645360, 76), (129825600, 196), (132972880, 1292), (134302112, 244), (138236208, 60), (138466048, 292), (147905552, 884), (176748448, 404), (183305264, 404), (184946880, 404), (185359696, 404), (187001312, 9284), (187330112, 27440), (189058016, 328412), (189470480, 12848), (191097872, 349564), (721758640, 1286256), (1034315904, 1180064), (1686320240, 17848), (1873063200, 104633647)]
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
