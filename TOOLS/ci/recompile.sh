#!/bin/sh
# recompile.sh — modul Toukiden 2 (PCSE00940) terdekripsi → kode C siap build.
# Pakai: TOOLS/ci/recompile.sh <folder_dump> <folder_kerja> <folder_vita-headers>
#   <folder_dump>: eboot.elf (atau *eboot.elf), libc.elf, libfiber.elf, libult.elf, libsystemgesture.elf
#   Hasil di <folder_kerja>/gen adalah turunan kode game: jangan di-commit atau diunggah ke tempat publik.
set -eu
R=$(cd "$(dirname "$0")/../.." && pwd); DUMP=$1; W=$2; VH=$3
mkdir -p "$W/gen" "$W/in"
for m in libc libfiber libult libsystemgesture; do
    [ -f "$DUMP/$m.elf" ] || { echo "tidak ada: $DUMP/$m.elf"; exit 1; }
    cp "$DUMP/$m.elf" "$W/in/$m.elf"
done
# nama berkas eboot disamakan: runtime memuat app0:eboot.elf
E=$DUMP/eboot.elf
[ -f "$E" ] || E=$(ls "$DUMP"/*eboot.elf 2>/dev/null | head -n 1)
[ -n "$E" ] && [ -f "$E" ] || { echo "tidak ada: $DUMP/eboot.elf"; exit 1; }
cp "$E" "$W/in/eboot.elf"
for m in libc libfiber libult libsystemgesture eboot; do
    echo "== $m"
    python3 "$R/TOOLS/vita_elf_prep.py" "$W/in/$m.elf" "$W/w_$m" --nid-db "$VH/db"
    stop=""
    # kode eboot berakhir di stub import pertama; alamatnya berbeda tiap versi game
    [ "$m" = eboot ] && stop="--stop-address=0x$(sort "$W/w_$m/imports.tsv" | head -n 1 | cut -f 1)"
    llvm-objdump -d --triple=thumbv7a-none-eabi --mcpu=cortex-a9 --mattr=+neon,+vfp3,+fp16 $stop "$W/w_$m/linked.elf" > "$W/w_$m/raw.s"
    if [ "$m" = libfiber ]; then
        python3 "$R/TOOLS/recomp/armrecomp.py" "$W/w_$m" "$W/o_$m" --override 80508000,80508064,80508098,805080B0,805080E4 --setjmp 80508098
    elif [ "$m" = eboot ]; then
        # cheat blacksmith (hle_cheat.c): punya bahan, kekurangan bahan, buang bahan, pernah dapat bahan (PCSE00940)
        python3 "$R/TOOLS/recomp/armrecomp.py" "$W/w_$m" "$W/o_$m" --hook 811526F6,81152786,811522BE,811529EE,8145250C
    else
        python3 "$R/TOOLS/recomp/armrecomp.py" "$W/w_$m" "$W/o_$m"
    fi
done
# urutan = urutan module_start
python3 "$R/TOOLS/recomp/recomp_link.py" "$W/link" "$W/w_libc:$W/o_libc:fallback:nostart" "$W/w_libfiber:$W/o_libfiber" "$W/w_libult:$W/o_libult" "$W/w_libsystemgesture:$W/o_libsystemgesture" "$W/w_eboot:$W/o_eboot"
cp "$W"/o_*/recomp_*_[0-9]*.c "$W"/link/* "$W/gen/"
