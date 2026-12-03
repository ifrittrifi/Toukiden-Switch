#!/bin/sh
# Butuh devkitPro (devkitA64 + libnx).
set -eu
cd "$(dirname "$0")"
export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
mkdir -p build
aarch64-none-elf-gcc -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE \
    -O3 -ffast-math -Wall -D__SWITCH__ -I"$DEVKITPRO/libnx/include" \
    source/main.c -o build/viewer.elf \
    -specs="$DEVKITPRO/libnx/switch.specs" -L"$DEVKITPRO/libnx/lib" -lnx -lm
nacptool --create "Toukiden Viewer" "ifrittrifi" "0.1" build/viewer.nacp
elf2nro build/viewer.elf build/toukiden-viewer.nro --nacp=build/viewer.nacp

# NRO uji kelayakan (tanpa kode/data game)
P="$DEVKITPRO/portlibs/switch"
aarch64-none-elf-gcc -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE \
    -O2 -Wall -D__SWITCH__ -I"$P/include" -I"$DEVKITPRO/libnx/include" \
    -c probe/main.c -o build/probe.o
# di-link dengan g++ karena Mesa membutuhkan libstdc++
aarch64-none-elf-g++ -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE \
    build/probe.o -o build/probe.elf \
    -specs="$DEVKITPRO/libnx/switch.specs" -L"$P/lib" -L"$DEVKITPRO/libnx/lib" \
    -lglad -lEGL -lglapi -ldrm_nouveau -lpthread -lnx -lm
nacptool --create "Toukiden Probe" "ifrittrifi" "0.1" build/probe.nacp
elf2nro build/probe.elf build/toukiden-probe.nro --nacp=build/probe.nacp
