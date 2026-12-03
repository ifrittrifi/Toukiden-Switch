# Kode pihak ketiga

| folder | sumber | versi | lisensi |
|---|---|---|---|
| `vita3k/shader`, `vita3k/gxm`, `vita3k/features`, `vita3k/util` (subset), `vita3k/renderer/src/texture/astc_formats.inc` | https://github.com/Vita3K/Vita3K | `3220343f8c4f566206f4d8a908ca9aa7038e883f` (2026-11-30) | GPL-2.0 (`vita3k/COPYING.txt`) |
| `glslang/SPIRV` (SpvBuilder, disassemble, doc, InReadableOrder, Logger, SpvPostProcess), `glslang/glslang/Include/visibility.h` | https://github.com/KhronosGroup/glslang | `fc9889c889561c5882e83819dcaffef5ed45529b` | `glslang/LICENSE.txt` |
| `spirv-cross` (core + GLSL) | https://github.com/KhronosGroup/SPIRV-Cross | `d8e3e2b141b8c8a167b2e3984736a6baacff316c` | Apache-2.0 (`spirv-cross/LICENSE`) |
| `fmt/include` | https://github.com/fmtlib/fmt | `1be298e1bd68957e4cd352e1f676f00e07dcfb57` | MIT (`fmt/LICENSE`) |

| `vita3k/renderer`, `vita3k/modules/SceGxm`, `vita3k/display`, `vita3k/threads`, `vita3k/mem`, `vita3k/config`, `vita3k/input`, `vita3k/kernel/include/kernel/types.h`, `vita3k/cpu/include/cpu/arm.h`, `vita3k/util` (subset src), `vita3k/shaders-builtin/vulkan`, `GPUOpen`, `ddspp` | Vita3K (commit di atas) | GPL-2.0 / lisensi masing-masing |
| `xxHash` (xxhash.h/.c) | https://github.com/Cyan4973/xxHash `e626a72bc2321cd320e953a0ccf1584cad60f363` | BSD-2 |
| `stb` (stb_image, stb_image_write) | https://github.com/nothings/stb `31c1ad37456438565541f4919958214b6e762fb4` | MIT/PD |
| `vulkan-headers` (header saja, untuk tipe) | https://github.com/KhronosGroup/Vulkan-Headers `d277a0a3cda9c682708c93279f0c72cd6b0ae3f3` | Apache-2.0/MIT |
| `vita3k/ngs`, `vita3k/codec` (PCM, ATRAC9, decoder), `vita3k/modules/SceNgsUser`, `vita3k/util/include/util/find.h` | Vita3K (commit di atas), tanpa perubahan | GPL-2.0 |
| `libatrac9` (isi folder `C/src`) | https://github.com/Thealexbarney/LibAtrac9 `82767fe38823c32536726ea798f392b0b49e66b9` (pin submodule Vita3K), tanpa perubahan | MIT (`libatrac9/LICENSE`) |
| `vita3k/modules/SceVideodec`, `vita3k/modules/SceAvPlayer`, `vita3k/codec/src/{h264,player}.cpp`, `vita3k/kernel/include/kernel/object_store.h`, `vita3k/util/include/util/lock_and_find.h` | Vita3K (commit di atas), tanpa perubahan | GPL-2.0 |

FFmpeg (libavformat, libavcodec, libswresample, libavutil) **tidak** disalin ke repo: build host memakai header FFmpeg 6.1 (`FFMPEG_INC`) dan library sistem (`AV_LIBS`).

Versi glslang/SPIRV-Cross/fmt = commit submodule Vita3K pada commit di atas.

Perubahan lokal:
- `vita3k/renderer/src/gl/surface_cache.cpp`: log tambahan (`SENRAN_PORT`) saat framebuffer tidak lengkap.
- `vita3k/renderer/src/gl/compile_program.cpp`: dump GLSL ke `cache/shaders/` (`SENRAN_PORT`) untuk port deko3d.
- `vita3k/renderer/src/gl/draw.cpp`: perekam render target dan state per draw, serta mode uji grafis (`SENRAN_PORT`, khusus Switch).
- `vita3k/renderer/src/gl/sync_state.cpp`: mode uji grafis untuk pembersihan masker (`SENRAN_PORT`, khusus Switch).
- `vita3k/modules/SceGxm/SceGxm.cpp`: pelacak uniform berisi NaN (`SENRAN_PORT`, khusus Switch).
- `vita3k/gxm/src/gxp.cpp`: tambah `#include <cassert>`.
- Kode Vita3K diubah dengan blok `#ifdef SENRAN_PORT` (Vulkan, overlay, swscale, SDL, OpenSSL dilepas; YUV420→RGB BT.601 manual; trim_copy tanpa std::ranges::to).
- `shim/`: pengganti `util/log.h` (spdlog → fmt ke stderr), `util/fs.h` (subset), `tracy/Tracy.hpp` (kosong).

Karena memakai kode Vita3K (GPL-2.0), seluruh proyek ini berlisensi GPL-2.0 (lihat `LICENSE` di root).

File Vita3K yang tidak ikut dibuild dihapus dari repo (config/src, display/src, mem/src, mem/tests, SceGxmInternal*.cpp, overlay renderer, xxhash.c — xxHash dipakai header-only lewat `XXH_INLINE_ALL`).
| `vita3k/renderer/src/vulkan`, `vita3k/renderer/include/renderer/vulkan`, `vita3k/vkutil` (tahap 2 Vulkan, BELUM dipakai build: belum disesuaikan untuk Switch) | Vita3K commit 3220343 | GPL-2.0 |
| `vma/vk_mem_alloc.h` | https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator `0f1a757` | MIT |
