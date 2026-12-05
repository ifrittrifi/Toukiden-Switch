/* Diagnostik sementara "bidikan shotgun tertutup objek" (dan mulut hitam): tekan L3 + R3 untuk mencatat semua draw
   satu frame ke debug.log. Paling banyak 3 kali per sesi. Hapus setelah selesai. */
#include <cstdio>
#ifdef __SWITCH__
extern "C" int switch_capture_combo(void);   // switch_input.c
#else
static int switch_capture_combo() { return 0; }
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
} // namespace renderer::vulkan
