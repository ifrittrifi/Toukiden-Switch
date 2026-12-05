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
        "vp=%d zo=%.4f zs=%.4f tex=%u/%u\n",
        dumps, n++, context.render_target->width, context.render_target->height, r.color_surface.data.address(),
        (unsigned)r.color_surface.colorFormat, ds.depth_data.address(), (int)ds.force_load, (int)ds.force_store, ds.background_depth,
        type, format, count, indices, vs.c_str(), fs.c_str(), context.current_pipeline != nullptr,
        (unsigned)r.front_depth_func, (unsigned)r.front_depth_write_mode, r.depth_bias_unit, r.depth_bias_slope,
        (unsigned)r.front_side_fragment_program_mode, (unsigned)r.front_stencil_state_op.func, (unsigned)r.cull_mode,
        (unsigned)r.front_polygon_mode, (int)fdata->blending.blendEnable,
        (unsigned)static_cast<VkColorComponentFlags>(fdata->blending.colorWriteMask),
        (int)fdata->blending.srcColorBlendFactor, (int)fdata->blending.dstColorBlendFactor,
        gxp.is_discard_used(), gxp.is_depth_replace_used(), (int)r.viewport_flat, r.z_offset, r.z_scale,
        (unsigned)vdata.texture_count, (unsigned)fdata->texture_count);
}

extern SceGxmTexture toukiden_frag_tex[SCE_GXM_MAX_TEXTURE_UNITS];   // texture.cpp
extern bool toukiden_frag_surface[SCE_GXM_MAX_TEXTURE_UNITS];

// Mulut hitam: catat tekstur yang dipakai shader wajah (fs 257adbec18003bdd). Tiap kombinasi dicatat sekali ke
// debug.log ([wajah]). Menekan L3 + R3 juga menyimpan isi mentahnya ke folder texdump (paling banyak 3 kali).
static void toukiden_face_probe(VKContext &context, const MemState &mem) {
    static constexpr uint8_t face[8] = { 0x25, 0x7a, 0xdb, 0xec, 0x18, 0x00, 0x3b, 0xdd };
    static std::vector<uint64_t> logged, saved;
    static unsigned frame, saves, lines;
    static bool held, requested;
    const unsigned swaps = senran_perf::swap_total.load(std::memory_order_relaxed);
    const bool combo = switch_capture_combo() != 0;
    if (combo && !held && saves < 3) requested = true;
    held = combo;
    if (requested) {   // simpan satu frame penuh sesudah tombol ditekan
        requested = false;
        frame = swaps + 1;
        saved.clear();
        saves++;
    }

    const auto *fdata = static_cast<const VKFragmentProgram *>(context.record.fragment_program.get(mem)->renderer_data.get());
    if (!std::equal(face, face + sizeof(face), fdata->hash.begin()))
        return;
    const bool saving = saves > 0 && swaps == frame;
    for (unsigned unit = 0; unit < 4 && unit < fdata->texture_count; unit++) {
        const SceGxmTexture &t = toukiden_frag_tex[unit];
        const uint32_t addr = t.data_addr << 2;
        const unsigned fmt = static_cast<unsigned>(gxm::get_format(t));
        const unsigned width = gxm::get_width(t), height = gxm::get_height(t);
        const uint64_t key = (static_cast<uint64_t>(addr) << 32) ^ (static_cast<uint64_t>(fmt) << 8) ^ (width << 18) ^ (height << 4) ^ unit;
        const bool log_it = lines < 400 && std::find(logged.begin(), logged.end(), key) == logged.end();
        const bool save_it = saving && std::find(saved.begin(), saved.end(), key) == saved.end();
        if (!log_it && !save_it)
            continue;
        const uint32_t size = gxm::texture_size_first_mip(t);
        const uint8_t *data = addr ? Ptr<const uint8_t>(addr).get(mem) : nullptr;
        size_t zeros = 0;
        uint32_t sum = 2166136261u;
        for (uint32_t i = 0; data && i < size; i++) {
            zeros += data[i] == 0;
            sum = (sum ^ data[i]) * 16777619u;
        }
        if (log_it) {
            logged.push_back(key);
            lines++;
            std::fprintf(stderr, "[wajah] swap=%u unit=%u addr=%08x fmt=%08x tipe=%x %ux%u mip=%u gamma=%u pal=%08x surface=%d "
                                 "ukuran=%u nol=%zu%% sum=%08x\n",
                swaps, unit, addr, fmt, static_cast<unsigned>(t.texture_type()), width, height, static_cast<unsigned>(t.mip_count),
                static_cast<unsigned>(t.gamma_mode), t.palette_addr << 6, static_cast<int>(toukiden_frag_surface[unit]), size,
                size ? zeros * 100 / size : 0, sum);
        }
        if (save_it) {
            saved.push_back(key);
            static const char *folder = "sdmc:/switch/Toukiden2-Switch/texdump";
            mkdir(folder, 0777);
            char path[192];
            std::snprintf(path, sizeof(path), "%s/%u_u%u_%08x_%08x_t%x_%ux%u.bin", folder, saves, unit, addr, fmt,
                static_cast<unsigned>(t.texture_type()), width, height);
            if (std::FILE *file = data ? std::fopen(path, "wb") : nullptr) {
                std::fwrite(data, 1, size, file);
                std::fclose(file);
                std::fprintf(stderr, "[wajah] disimpan %s\n", path);
            }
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
