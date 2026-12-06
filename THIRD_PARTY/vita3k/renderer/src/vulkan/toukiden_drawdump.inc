/* Diagnostik sementara "bidikan shotgun tertutup objek" (dan mulut hitam): tekan L3 + R3 untuk mencatat semua draw
   satu frame ke debug.log. Paling banyak 3 kali per sesi. Hapus setelah selesai. */
#include <gxm/functions.h>
#include <mem/ptr.h>

#include <algorithm>
#include <cstdio>
#include <vector>
#include <sys/stat.h>
#ifdef __SWITCH__
extern "C" int switch_capture_combo(void);   // switch_input.c
extern "C" int switch_mode_combo(void);
#else
static int switch_capture_combo() { return 0; }
static int switch_mode_combo() { return 0; }
#endif

namespace renderer::vulkan {
static void toukiden_draw_dump(VKContext &context, int type, int format, uint32_t indices, size_t count, const MemState &mem) {
    static unsigned frame, dumps, n;
    static bool active, requested, held;
    const unsigned swaps = senran_perf::swap_total.load(std::memory_order_relaxed);
    const bool combo = switch_capture_combo() != 0;
    if (combo && !held && dumps < 3) requested = true;
    held = combo;
    if (swaps != frame) {
        if (active) std::fprintf(stderr, "[draw] selesai dump %u: %u draw\n", dumps, n);
        frame = swaps;
        active = requested;
        requested = false;
        if (active) {
            dumps++;
            n = 0;
            std::fprintf(stderr, "[draw] mulai dump %u pada swap %u\n", dumps, swaps);
        }
    }
    if (!active || n >= 800) return;

    const GxmRecordState &r = context.record;
    const SceGxmFragmentProgram &fp = *r.fragment_program.get(mem);
    const SceGxmProgram &gxp = *fp.program.get(mem);
    const auto *fdata = static_cast<const VKFragmentProgram *>(fp.renderer_data.get());
    const auto &vdata = *r.vertex_program.get(mem)->renderer_data;
    const auto &ds = r.depth_stencil_surface;
    const std::string fs = hex_string(fdata->hash).substr(0, 16), vs = hex_string(vdata.hash).substr(0, 16);
    std::fprintf(stderr,
        "[draw] %u.%u rt=%ux%u col=%x/%x ds=%x load=%d store=%d bg=%.3f prim=%x if=%x n=%zu idx=%x vs=%s fs=%s pipa=%d "
        "z=%x/%x bias=%d,%d fp=%x stc=%x cull=%x poly=%x blend=%d mask=%x rgb=%d,%d discard=%d depthrep=%d "
        "vp=%d zo=%.4f zs=%.4f tex=%u/%u clip=%x %d,%d-%d,%d\n",
        dumps, n++, context.render_target->width, context.render_target->height, r.color_surface.data.address(),
        (unsigned)r.color_surface.colorFormat, ds.depth_data.address(), (int)ds.force_load, (int)ds.force_store, ds.background_depth,
        type, format, count, indices, vs.c_str(), fs.c_str(), context.current_pipeline != nullptr,
        (unsigned)r.front_depth_func, (unsigned)r.front_depth_write_mode, r.depth_bias_unit, r.depth_bias_slope,
        (unsigned)r.front_side_fragment_program_mode, (unsigned)r.front_stencil_state_op.func, (unsigned)r.cull_mode,
        (unsigned)r.front_polygon_mode, (int)fdata->blending.blendEnable,
        (unsigned)static_cast<VkColorComponentFlags>(fdata->blending.colorWriteMask),
        (int)fdata->blending.srcColorBlendFactor, (int)fdata->blending.dstColorBlendFactor,
        gxp.is_discard_used(), gxp.is_depth_replace_used(), (int)r.viewport_flat, r.z_offset, r.z_scale,
        (unsigned)vdata.texture_count, (unsigned)fdata->texture_count, (unsigned)r.region_clip_mode,
        (int)r.region_clip_min.x, (int)r.region_clip_min.y, (int)r.region_clip_max.x, (int)r.region_clip_max.y);
}

extern SceGxmTexture toukiden_frag_tex[SCE_GXM_MAX_TEXTURE_UNITS];   // texture.cpp
extern bool toukiden_frag_surface[SCE_GXM_MAX_TEXTURE_UNITS];

// Mulut hitam: saat L3 + R3 ditekan, semua draw di target utama yang memakai 3 tekstur atau lebih pada satu frame
// dicatat ke debug.log ([wajah]) dan isi mentah teksturnya disimpan ke folder texdump. Paling banyak 2 kali per sesi.
// Shader wajah tidak sama di tiap adegan, jadi tidak disaring per shader.
static void toukiden_face_probe(VKContext &context, const MemState &mem) {
    static std::vector<uint64_t> saved;
    static unsigned frame, saves, files, number;
    static bool held, requested;
    const bool combo = switch_capture_combo() != 0;
    const bool pressed = combo && !held;
    held = combo;
    if (!pressed && !requested && saves == 0)
        return;   // tidak dipakai: tanpa biaya tambahan

    const unsigned swaps = senran_perf::swap_total.load(std::memory_order_relaxed);
    // tekanan yang berdekatan (tombol memantul) tidak dihitung dua kali
    if (pressed && saves < 2 && (saves == 0 || swaps - frame > 60))
        requested = true;
    if (requested) {   // satu frame penuh sesudah tombol ditekan
        requested = false;
        frame = swaps + 1;
        saves++;
        saved.clear();
        number = 0;
    }
    if (swaps != frame || context.render_target->width < 960)
        return;

    const auto *fdata = static_cast<const VKFragmentProgram *>(context.record.fragment_program.get(mem)->renderer_data.get());
    if (fdata->texture_count < 3)
        return;
    const std::string fs = hex_string(fdata->hash).substr(0, 16);
    const unsigned draw = number++;
    for (unsigned unit = 0; unit < fdata->texture_count && unit < SCE_GXM_MAX_TEXTURE_UNITS; unit++) {
        const SceGxmTexture &t = toukiden_frag_tex[unit];
        const uint32_t addr = t.data_addr << 2;
        const unsigned fmt = static_cast<unsigned>(gxm::get_format(t));
        const unsigned type = static_cast<unsigned>(t.texture_type()) >> 29;
        const unsigned width = gxm::get_width(t), height = gxm::get_height(t);
        const bool surface = toukiden_frag_surface[unit];
        std::fprintf(stderr, "[wajah] %u.%u fs=%s unit=%u addr=%08x fmt=%08x tipe=%u %ux%u gamma=%u pal=%08x surface=%d\n",
            saves, draw, fs.c_str(), unit, addr, fmt, type, width, height, static_cast<unsigned>(t.gamma_mode),
            t.palette_addr << 6, static_cast<int>(surface));
        const uint64_t key = (static_cast<uint64_t>(addr) << 32) ^ (static_cast<uint64_t>(fmt) << 3) ^ (width << 16) ^ height;
        if (surface || !addr || files >= 600 || std::find(saved.begin(), saved.end(), key) != saved.end())
            continue;   // isi surface hanya ada di GPU, tidak bisa disimpan dari memori game
        saved.push_back(key);
        const uint32_t size = gxm::texture_size_first_mip(t);
        const uint8_t *data = Ptr<const uint8_t>(addr).get(mem);
        if (!data || size > 4 * 1024 * 1024)
            continue;
        static const char *folder = "sdmc:/switch/Toukiden2-Switch/texdump";
        mkdir(folder, 0777);
        char path[192];
        std::snprintf(path, sizeof(path), "%s/%u_%08x_%08x_t%u_%ux%u.bin", folder, saves, addr, fmt, type, width, height);
        if (std::FILE *file = std::fopen(path, "wb")) {
            std::fwrite(data, 1, size, file);
            std::fclose(file);
            files++;
        } else {
            std::fprintf(stderr, "[wajah] gagal menyimpan %s\n", path);
        }
    }
}

// Uji mulut hitam: tiap tekan R3 + minus, satu fragment shader di target utama disembunyikan, bergiliran.
// Nomor dan hash-nya dicatat ke debug.log; setelah nomor terakhir semua tampil lagi. Mengembalikan true = lewati draw.
static bool toukiden_hide_test(VKContext &context, const MemState &mem) {
    static std::vector<Sha256Hash> shaders;
    static unsigned frame, mode;
    static bool held, collecting;
    const bool combo = switch_mode_combo() != 0;
    const bool pressed = combo && !held;
    held = combo;
    if (!pressed && !collecting && mode == 0)
        return false;   // tidak dipakai: tanpa biaya tambahan

    const unsigned swaps = senran_perf::swap_total.load(std::memory_order_relaxed);
    if (pressed) {
        if (mode == 0 && !collecting) {
            shaders.clear();   // daftar dikumpulkan dari satu frame penuh sesudah tekanan pertama
            collecting = true;
            frame = swaps + 1;
        } else if (!collecting) {
            mode = mode < shaders.size() ? mode + 1 : 0;
            if (mode)
                std::fprintf(stderr, "[uji] %u/%zu sembunyikan fs=%s\n", mode, shaders.size(), hex_string(shaders[mode - 1]).substr(0, 16).c_str());
            else
                std::fprintf(stderr, "[uji] selesai: semua tampil\n");
        }
    }
    if (context.render_target->width < 960)
        return false;
    const auto *fdata = static_cast<const VKFragmentProgram *>(context.record.fragment_program.get(mem)->renderer_data.get());
    if (collecting) {
        if (swaps == frame) {
            if (std::find(shaders.begin(), shaders.end(), fdata->hash) == shaders.end())
                shaders.push_back(fdata->hash);
        } else if (static_cast<int>(swaps - frame) > 0 && !shaders.empty()) {
            collecting = false;
            mode = 1;
            std::fprintf(stderr, "[uji] 1/%zu sembunyikan fs=%s\n", shaders.size(), hex_string(shaders[0]).substr(0, 16).c_str());
        }
    }
    return mode != 0 && fdata->hash == shaders[mode - 1];
}
} // namespace renderer::vulkan
