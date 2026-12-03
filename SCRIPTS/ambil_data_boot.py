#!/usr/bin/env python3
"""Kumpulkan data kecil untuk uji boot (jangan diunggah ke repository).
Isi data.zip: LINKDATA.IDX, 10 MB pertama LINKDATA.BIN, daftar nama+ukuran file.
Pakai: python ambil_data_boot.py [folder_game]"""
import os, sys, zipfile

root = sys.argv[1] if len(sys.argv) > 1 else "/storage/emulated/0/ATOUKIDEN/PCSE00940"
out = "/storage/emulated/0/Download/data.zip"
if not os.path.isdir(root):
    sys.exit("Folder game tidak ada: " + root)
names, found = [], set()
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for d, _, files in os.walk(root):
        for f in files:
            p = os.path.join(d, f)
            names.append(f"{os.path.getsize(p)} {os.path.relpath(p, root)}")
            if f.upper() == "LINKDATA.IDX":
                z.write(p, f)
                found.add("IDX")
            elif f.upper() == "LINKDATA.BIN":
                with open(p, "rb") as h:
                    z.writestr("awal.bin", h.read(10_000_000))
                found.add("BIN")
    z.writestr("daftar.txt", "\n".join(sorted(names, key=lambda s: s.split(" ", 1)[1])))
print("SELESAI:", out, "| ditemukan:", ", ".join(sorted(found)) or "tidak ada LINKDATA")
