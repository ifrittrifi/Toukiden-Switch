#!/bin/sh
# build.sh — bangun program simulasi (Linux x86-64) dari source port yang sama dengan NRO, ditambah sim/host.cpp.
# Pakai: sim/build.sh <folder_gen> <folder_keluaran> <prefix_ffmpeg>
set -u
R=$(cd "$(dirname "$0")/.." && pwd); OUT=$1; B=$2; FF=$3
T=$R/THIRD_PARTY; V=$T/vita3k; C=$R/SOURCE/PLATFORM
mkdir -p "$B/obj" "$B/err"
INC="-I$C/vita3k_compat/include -I$R/TOOLS/recomp -I$R/TOOLS/recomp/hle -I$OUT -I$T/shim -I$V/shader/include -I$V/gxm/include -I$V/features/include -I$V/util/include -I$V/renderer/include -I$V/display/include -I$V/threads/include -I$V/mem/include -I$V/config/include -I$V/input/include -I$V/kernel/include -I$V/cpu/include -I$V -I$T/glslang -I$T/spirv-cross -I$T/fmt/include -I$T/xxHash -I$T/stb -I$T/GPUOpen -I$T/vulkan-headers -I$T/vma -I$T/concurrentqueue -I$V/vkutil/include -I$T/ddspp -I$V/ngs/include -I$V/codec/include -I$T/libatrac9 -I$FF/include"
DEF="-DFMT_HEADER_ONLY -DXXH_INLINE_ALL -DSENRAN_PORT -DSENRAN_SIM -DSENRAN_VK_MESA -DSENRAN_VULKAN -D_GNU_SOURCE -DVK_NO_PROTOTYPES -DVULKAN_HPP_NO_CONSTRUCTORS -DVULKAN_HPP_NO_SPACESHIP_OPERATOR -DVULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1 -DVULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL=0"
SRC="$V/renderer/src/*.cpp $V/renderer/src/texture/*.cpp $V/util/src/*.cpp $V/modules/SceGxm/SceGxm.cpp $V/gxm/src/*.cpp $V/shader/src/*.cpp $V/shader/src/translator/*.cpp $V/ngs/src/*.cpp $V/ngs/src/modules/*.cpp $V/codec/src/*.cpp $V/modules/SceNgsUser/SceNgs.cpp $V/modules/SceVideodec/SceVideodecUser.cpp $V/modules/SceAvPlayer/SceAvPlayer.cpp $T/glslang/SPIRV/SpvBuilder.cpp $T/glslang/SPIRV/disassemble.cpp $T/glslang/SPIRV/doc.cpp $T/glslang/SPIRV/InReadableOrder.cpp $T/glslang/SPIRV/Logger.cpp $T/glslang/SPIRV/SpvPostProcess.cpp $T/spirv-cross/*.cpp $C/vita3k_compat/src/*.cpp $V/vkutil/src/*.cpp $R/sim/*.cpp"
SRC="$SRC $(ls $V/renderer/src/vulkan/*.cpp | grep -v overlay_renderer.cpp | tr '\n' ' ')"
SRC="$SRC $T/libatrac9/*.c $OUT/*.c $R/TOOLS/recomp/rt_host.c $R/TOOLS/recomp/hle/*.c $R/TOOLS/recomp/main_boot.c"
export B INC DEF
for f in $SRC; do echo "$f"; done | xargs -P"$(nproc)" -I{} sh -c '
  n=$(echo {} | sed "s|/|_|g"); o="$B/obj/$n.o"
  [ "$o" -nt {} ] && exit 0
  case {} in *.c) cc="gcc -std=gnu11";; *) cc="g++ -std=gnu++23";; esac
  case {} in */recomp_*_[0-9][0-9][0-9].c) x="-O1 -DRECOMP_CODE";; */glslang/*|*/spirv-cross/*) x=-O1;; *) x="-O2 -g1";; esac
  if $cc $x -march=native -fno-strict-aliasing -fwrapv -w -fmax-errors=6 -fno-omit-frame-pointer $DEF $INC -c {} -o "$o" 2> "$B/err/$n.log"; then rm "$B/err/$n.log"; else rm -f "$o"; fi'
gagal=$(ls "$B/err" | wc -l); echo "gagal kompilasi: $gagal"
[ "$gagal" = 0 ] || { grep -hE "error" "$B"/err/*.log | head -${ERR:-30}; exit 1; }
g++ -rdynamic -o "$B/toukiden-sim" "$B"/obj/*.o -L"$FF/lib" -lavformat -lavcodec -lswscale -lswresample -lavutil -lz -lpthread -ldl -lm 2> "$B/link.log" || { grep -oE "undefined reference to .*" "$B/link.log" | sort | uniq -c | sort -rn | head -50; tail -5 "$B/link.log"; exit 1; }
echo "jadi: $B/toukiden-sim"
