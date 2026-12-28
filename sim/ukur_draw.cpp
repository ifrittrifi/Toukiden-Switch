// ukur_draw.cpp — catat tiap draw pada frame contoh: jumlah piksel yang lolos uji depth, shader, dan keadaannya (hanya simulasi)
//   SIM_UKUR=<berkas csv>  SIM_UKUR_TIAP=<jarak frame>
#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/vulkan/state.h>
#include <renderer/vulkan/types.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace renderer::vulkan {
namespace {
constexpr uint32_t MAX_DRAWS = 4096;
struct Row {
    uint32_t vh, fh, count, instances, color, depth, w, h;
    int blend, depth_func, depth_write, cull, mode, scissor;
};
std::vector<Row> rows;
vk::QueryPool pool;
bool active = false, waiting = false;
uint64_t frame = 0;
std::FILE *out = nullptr;
} // namespace

bool sim_draw_begin(VKContext &context, uint32_t vh, uint32_t fh, uint32_t count, uint32_t instances) {
    static const char *path = std::getenv("SIM_UKUR");
    static const uint64_t every = std::getenv("SIM_UKUR_TIAP") ? std::strtoull(std::getenv("SIM_UKUR_TIAP"), nullptr, 0) : 50;
    if (!path)
        return false;
    VKState &state = context.state;
    const uint64_t now = state.frame_timestamp;
    if (!pool) {
        pool = state.device.createQueryPool({ .queryType = vk::QueryType::eOcclusion, .queryCount = MAX_DRAWS });
        out = std::fopen(path, "w");
        std::fprintf(out, "frame,i,vh,fh,piksel,indeks,instance,color,depth,w,h,blend,func,write,cull,mode,scissor\n");
    }
    if (active && now != frame) {
        active = false;
        waiting = true;
    }
    if (waiting && now >= frame + 4) {
        std::vector<uint64_t> n(rows.size() + 1);
        if (!rows.empty()
            && state.device.getQueryPoolResults(pool, 0, rows.size(), rows.size() * 8, n.data(), 8, vk::QueryResultFlagBits::e64) == vk::Result::eSuccess) {
            for (size_t i = 0; i < rows.size(); i++) {
                const Row &r = rows[i];
                std::fprintf(out, "%llu,%zu,%08x,%08x,%llu,%u,%u,%08x,%08x,%u,%u,%d,%d,%d,%d,%d,%d\n", (unsigned long long)frame, i, r.vh, r.fh,
                    (unsigned long long)n[i], r.count, r.instances, r.color, r.depth, r.w, r.h, r.blend, r.depth_func, r.depth_write, r.cull, r.mode, r.scissor);
            }
            std::fflush(out);
        }
        waiting = false;
    }
    if (!active && !waiting && now % every == 0) {
        active = true;
        frame = now;
        rows.clear();
        context.prerender_cmd.resetQueryPool(pool, 0, MAX_DRAWS);
    }
    if (!active || rows.size() >= MAX_DRAWS)
        return false;
    const GxmRecordState &r = context.record;
    const auto &program = *static_cast<const VKFragmentProgram *>(r.fragment_program.get(*context.sim_mem)->renderer_data.get());
    rows.push_back({ vh, fh, count, instances, r.color_surface.data.address(), r.depth_stencil_surface.depth_data.address(), context.render_target->width,
        context.render_target->height, program.blending.blendEnable ? int(program.blending.dstColorBlendFactor) + 1 : 0, int(r.front_depth_func >> 22),
        r.front_depth_write_mode == SCE_GXM_DEPTH_WRITE_ENABLED, int(r.cull_mode), r.front_side_fragment_program_mode == SCE_GXM_FRAGMENT_PROGRAM_ENABLED,
        int(context.scissor.extent.width * context.scissor.extent.height) });
    context.render_cmd.beginQuery(pool, rows.size() - 1, vk::QueryControlFlagBits::ePrecise);
    return true;
}
void sim_draw_end(VKContext &context) {
    context.render_cmd.endQuery(pool, rows.size() - 1);
}
} // namespace renderer::vulkan
