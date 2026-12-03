#!/usr/bin/env python3
"""Potongan LINKDATA.BIN tahap 2 + 8 MB awal BGM.g1l (jangan diunggah ke repository).
Hasil: data3.zip di folder Download."""
import os, sys, zipfile

RANGES = [(34597952, 1604), (41164368, 1604), (42815584, 1604), (49382000, 580), (54105216, 124), (58038352, 1628), (84658976, 892), (91940592, 892), (121045696, 780), (127408912, 252), (127918816, 708), (128645360, 76), (129825600, 196), (132972880, 1292), (134302112, 244), (138236208, 60), (138466048, 292), (147905552, 884), (176748448, 404), (183305264, 404), (184946880, 404), (185359696, 404), (187001312, 9284), (187330112, 27440), (189058016, 328412), (189470480, 12848), (191097872, 349564), (721758640, 1286256), (1034315904, 1180064), (1676937472, 48364), (1680427248, 30136), (1681525936, 26428), (1686167024, 183472), (1873063200, 4742028), (1878756640, 634284), (1975442720, 1068396), (1976659232, 794380), (1977601312, 95535)]
root = sys.argv[1] if len(sys.argv) > 1 else "/storage/emulated/0/ATOUKIDEN/PCSE00940"
found = {}
for d, _, files in os.walk(root):
    for f in files:
        found[f.upper()] = os.path.join(d, f)
if "LINKDATA.BIN" not in found or "BGM.G1L" not in found:
    sys.exit("LINKDATA.BIN atau BGM.g1l tidak ditemukan di " + root)
with zipfile.ZipFile("/storage/emulated/0/Download/data3.zip", "w", zipfile.ZIP_DEFLATED) as z:
    with open(found["LINKDATA.BIN"], "rb") as h:
        for off, size in RANGES:
            h.seek(off)
            z.writestr(f"off_{off}", h.read(size))
    with open(found["BGM.G1L"], "rb") as h:
        z.writestr("bgm_0", h.read(8_000_000))
print("SELESAI: data3.zip di folder Download")
