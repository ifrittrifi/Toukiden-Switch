#!/bin/sh
# switch_compile_check.sh — membangun Toukiden2-Switch.nro (renderer Vulkan/NVK, SDK Mesa Horizon BO2) dengan devkitA64.
# Dijalankan di dalam container devkitpro/devkita64; wajib: MESA_SDK (folder portlibs SDK BO2)
# dan MESABO2 (folder repo MesaBO2-Switch: stub libelf dan rantai tautan driver).
# Pakai: TOOLS/ci/switch_compile_check.sh <folder_gen> <folder_keluaran>
set -u
R=$(cd "$(dirname "$0")/../.." && pwd); OUT=$1; B=$2
DKP=${DEVKITPRO:-/opt/devkitpro}; PORT=$DKP/portlibs/switch
mkdir -p "$B/obj" "$B/err"
T=$R/THIRD_PARTY; V=$T/vita3k; C=$R/SOURCE/PLATFORM
KHR=$PORT/include; FFMPEG_INC=$PORT/include
: "${MESA_SDK:?MESA_SDK harus menunjuk folder portlibs SDK Mesa Horizon (BO2)}"
: "${MESABO2:?MESABO2 harus menunjuk folder repo MesaBO2-Switch}"
INC="-I$C/vita3k_compat/include -I$R/TOOLS/recomp -I$R/TOOLS/recomp/hle -I$OUT -I$T/shim -I$V/shader/include -I$V/gxm/include -I$V/features/include -I$V/util/include -I$V/renderer/include -I$V/display/include -I$V/threads/include -I$V/mem/include -I$V/config/include -I$V/input/include -I$V/kernel/include -I$V/cpu/include -I$V -I$T/glslang -I$T/spirv-cross -I$T/fmt/include -I$T/xxHash -I$T/stb -I$T/GPUOpen -I$T/vulkan-headers -I$T/vma -I$T/concurrentqueue -I$V/vkutil/include -I$T/ddspp -I$V/ngs/include -I$V/codec/include -I$T/libatrac9 -I$FFMPEG_INC -DFMT_HEADER_ONLY -DXXH_INLINE_ALL -DSENRAN_PORT"
CXXSRC="$V/renderer/src/*.cpp $V/renderer/src/texture/*.cpp $V/util/src/*.cpp $V/modules/SceGxm/SceGxm.cpp $V/gxm/src/*.cpp $V/shader/src/*.cpp $V/shader/src/translator/*.cpp $V/ngs/src/*.cpp $V/ngs/src/modules/*.cpp $V/codec/src/*.cpp $V/modules/SceNgsUser/SceNgs.cpp $V/modules/SceVideodec/SceVideodecUser.cpp $V/modules/SceAvPlayer/SceAvPlayer.cpp $T/glslang/SPIRV/SpvBuilder.cpp $T/glslang/SPIRV/disassemble.cpp $T/glslang/SPIRV/doc.cpp $T/glslang/SPIRV/InReadableOrder.cpp $T/glslang/SPIRV/Logger.cpp $T/glslang/SPIRV/SpvPostProcess.cpp $T/spirv-cross/*.cpp $C/vita3k_compat/src/*.cpp $C/host/*.cpp"
CSRC="$T/libatrac9/*.c $OUT/*.c $R/TOOLS/recomp/rt_host.c $R/TOOLS/recomp/hle/*.c $R/TOOLS/recomp/main_boot.c"
ARCH="-I$C/switch/include -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -fno-omit-frame-pointer -D__SWITCH__ -isystem $DKP/libnx/include -isystem $PORT/include"
PATH=$DKP/devkitA64/bin:$PATH
aarch64-none-elf-gcc --version | head -1 > "$B/report.txt"
{ echo "paket portlibs:"; dkp-pacman -Q 2>/dev/null | grep -E '^(switch-(ffmpeg|zlib|libexpat)|libnx|devkitA64)'; } >> "$B/report.txt"
# sumber khusus Switch menggantikan host/ (FrameHost Vulkan lewat VK_NN_vi_surface)
SW_CPP=$(ls $C/switch/*.cpp)
CXXSRC=$(printf '%s' "$CXXSRC" | sed "s|$C/host/\*.cpp|$(echo $SW_CPP)|")
ARCH="$ARCH -DSENRAN_VK_MESA -DSENRAN_VULKAN -D_GNU_SOURCE -D_DEFAULT_SOURCE -DVK_NO_PROTOTYPES -DVULKAN_HPP_NO_CONSTRUCTORS -DVULKAN_HPP_NO_SPACESHIP_OPERATOR -DVULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1 -DVULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL=0"
CXXSRC="$CXXSRC $(ls $V/renderer/src/vulkan/*.cpp | grep -v overlay_renderer.cpp | tr '\n' ' ') $V/vkutil/src/*.cpp"
dkp-pacman -S --needed --noconfirm switch-zlib switch-libexpat > "$B/pacman.log" 2>&1 || tail -5 "$B/pacman.log"
CSRC="$CSRC $C/switch/*.c $C/switch/*.S $MESABO2/src/elf_stubs.c"
ARCH="$ARCH -DSENRAN_COMMIT=\"${COMMIT:-lokal}\""
export B INC ARCH
for f in $CXXSRC $CSRC; do echo "$f"; done | xargs -P"$(nproc)" -I{} sh -c '
  n=$(echo {} | sed "s|/|_|g")
  case {} in *.c|*.S) cc="aarch64-none-elf-gcc -std=gnu11";; *) cc="aarch64-none-elf-g++ -std=gnu++23";; esac
  case {} in */TOOLS/recomp/hle/*|*/PLATFORM/switch/*) opt=-O1;; *) opt=-O2;; esac   # coroutine/TLS tetap -O1
  case {} in */recomp_*_[0-9][0-9][0-9].c) opt="$opt -DRECOMP_CODE";; esac   # kode guest: MEM const (recomp_cpu.h)
  if $cc $opt -fno-strict-aliasing -fwrapv -w -fmax-errors=8 $ARCH $INC -c {} -o "$B/obj/$n.o" 2> "$B/err/$n.log"; then rm "$B/err/$n.log"; fi'
ok=$(find "$B/obj" -name '*.o' | wc -l); gagal=$(find "$B/err" -name '*.log' | wc -l)
{
    echo "berhasil: $ok  gagal: $gagal"
    echo "--- error unik terbanyak"
    cat "$B"/err/*.log 2>/dev/null | grep -E '(fatal )?error:' | sed -E 's/^[^ ]+: //' | sort | uniq -c | sort -rn | head -40
    echo "--- per file (3 error pertama)"
    for l in "$B"/err/*.log; do [ -f "$l" ] || continue; echo "== $(basename "$l" .log)"; grep -m3 -E '(fatal )?error:' "$l"; done
} >> "$B/report.txt"
link_game() {
    SA="$MESA_SDK/lib/libvulkan.a $PORT/lib/libexpat.a $MESA_SDK/lib/libzstd.a $PORT/lib/libz.a $DKP/libnx/lib/libnx.a"
    aarch64-none-elf-g++ -specs="$DKP/libnx/switch.specs" -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE \
        -Wl,-z,notext -Wl,-u,vkGetInstanceProcAddr "$B"/obj/*.o -L"$PORT/lib" -L"$DKP/libnx/lib" $AVLIBS \
        $SA $SA -lstdc++ -lm -pthread -o "$B/game.elf" 2> "$B/link.log"
}
hasil=1
if [ "$gagal" -eq 0 ] && [ "$ok" -gt 0 ]; then
    AVLIBS=$(PKG_CONFIG_LIBDIR="$PORT/lib/pkgconfig" pkg-config --static --libs libavformat libavcodec libswresample libavutil 2>/dev/null) \
        || AVLIBS="-lavformat -lavcodec -lswresample -lavutil -lz -lbz2"
    if link_game; then
        mkdir -p "$B/romfs" && cp -r "$V/shaders-builtin" "$B/romfs/"
        aarch64-none-elf-nm -n --defined-only "$B/game.elf" | grep -E ' [tTwW] ' > "$B/romfs/symbols.txt"
        NRO_NAME=Toukiden2-Switch; TITLE="Toukiden 2"
        # ikon opsional (JPEG 256x256); tanpa berkas ini dipakai ikon bawaan
        ICON=""; [ -f "$C/switch/icon.jpg" ] && ICON="--icon=$C/switch/icon.jpg"
        "$DKP/tools/bin/nacptool" --create "$TITLE" "Toukiden-Switch" "0.0.1" "$B/game.nacp" &&
        "$DKP/tools/bin/elf2nro" "$B/game.elf" "$B/$NRO_NAME.nro" --nacp="$B/game.nacp" $ICON --romfsdir="$B/romfs" &&
        { echo "NRO: berhasil dibuat" >> "$B/report.txt"; hasil=0; }
    else
        {
            echo "--- link gagal; simbol tidak ditemukan:"
            grep -oE "undefined reference to .*" "$B/link.log" | sort | uniq -c | sort -rn | head -60
            echo "--- akhir log link"; tail -30 "$B/link.log"
        } >> "$B/report.txt"
    fi
fi
cat "$B/report.txt"
exit $hasil
