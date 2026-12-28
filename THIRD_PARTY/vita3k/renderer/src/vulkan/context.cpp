// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <string>
#include <renderer/vulkan/types.h>

#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/vulkan/state.h>

#include <gxm/functions.h>
#include <renderer/functions.h>
#include <shader/spirv_recompiler.h>

#include <algorithm>
#include <util/log.h>
#ifdef SENRAN_PORT
#include <senran_perf.h>
#endif
#include <util/overloaded.h>

namespace renderer::vulkan {

void VKState::wait_thread_function(const MemState &mem) {
    // try to wait for multiple fences at the same time if possible
    std::vector<vk::Fence> fences;

    auto wait_for_fences = [&]() {
        while (!fences.empty()) {
            // timeout so we can check for shutdown
            auto result = device.waitForFences(fences, VK_TRUE, 100'000'000ULL);
            if (result == vk::Result::eSuccess) {
                // don't reset them
                fences.clear();
                return;
            }
            if (result == vk::Result::eTimeout) {
                if (request_queue.is_aborted()) {
                    fences.clear();
                    return;
                }
                continue;
            }
            LOG_ERROR("Could not wait for fences.");
            assert(false);
            fences.clear();
            return;
        }
    };

    while (true) {
        auto wait_request = request_queue.pop();

        if (!wait_request)
            break;

        std::visit(overloaded{
                       [&](FenceWaitRequest &request) {
                           fences.push_back(request.fence);
                       },
                       [&](NotificationRequest &request) {
                           if (request.notifications[0].address || request.notifications[1].address) {
                               wait_for_fences();

                               // same as in handle_sync_surface_data
                               std::unique_lock<std::mutex> lock(notification_mutex);

                               if (request.notifications[0].address)
                                   *request.notifications[0].address.get(mem) = request.notifications[0].value;
                               if (request.notifications[1].address)
                                   *request.notifications[1].address.get(mem) = request.notifications[1].value;

                               // unlocking before a notify should be faster
                               lock.unlock();
                               notification_ready.notify_all();
                           }
                       },
                       [&](FrameDoneRequest &request) {
                           wait_for_fences();

                           // don't reset them, the reset will be done in the new_frame function
                           // and these fences can still be waited for during texture uploading
                           std::unique_lock<std::mutex> lock(new_frame_mutex);
                           last_frame_waited = request.frame_timestamp;
                           lock.unlock();
                           new_frame_condv.notify_one();
                       },
                       [&](BufferSyncRequest &request) {
                           wait_for_fences();
                           auto mem_it = mapped_memories.lower_bound(request.location);
                           if (mem_it == mapped_memories.end() || mem_it->first + mem_it->second.size < request.location + request.size) {
                               LOG_ERROR("Buffer Sync request for {}-{} is not fully mapped", log_hex(request.location), log_hex(request.location + request.size));
                               return;
                           }
                           uint8_t *src = reinterpret_cast<uint8_t *>(std::get<vkutil::Buffer>(mem_it->second.buffer_impl).mapped_data);
                           src += request.location - mem_it->first;
                           memcpy(Ptr<void>(request.location).get(mem), src, request.size);
                       },
                       [&](PostSurfaceSyncRequest &request) {
                           wait_for_fences();

                           surface_cache.perform_post_surface_sync(mem, request.cache_info);
                       },
                       [&](SyncSignalRequest &request) {
                           wait_for_fences();

                           renderer::subject_done(request.sync, request.timestamp);
                       },
                       [&](CallbackRequest &request) {
                           if (request.callback) {
                               (*request.callback)();
                               delete request.callback;
                           }
                       } },
            *wait_request);
    }
}

void set_context(VKContext &context, MemState &mem, VKRenderTarget *rt, const FeatureState &features) {
    context.render_target = rt;
    context.scene_timestamp++;
    context.gxm_scene_id++;
    context.state.texture_cache.current_scene_timestamp = context.scene_timestamp;

    SceGxmColorSurface *color_surface_fin = &context.record.color_surface;
    // set these values for the pipeline cache
    context.record.color_base_format = gxm::get_base_format(color_surface_fin->colorFormat);
    context.record.is_gamma_corrected = static_cast<bool>(color_surface_fin->gamma);
    vk::Format vk_format = color::translate_surface_format(context.record.color_base_format,
        context.state.support_native_rgba4_surface, features.support_shader_interlock);

    if (color_surface_fin->gamma && vk_format == vk::Format::eR8G8B8A8Unorm) {
        vk_format = vk::Format::eR8G8B8A8Srgb;
    }

    if (color_surface_fin->data.address() == 0) {
        color_surface_fin = nullptr;

        // set back default values
        vk_format = vk::Format::eR8G8B8A8Unorm;
        context.record.color_surface.downscale = static_cast<bool>(rt->multisample_mode);
        context.record.is_gamma_corrected = false;
        context.record.is_maskupdate = false;
        context.record.color_base_format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
    }
    context.current_color_format = vk_format;

    if (rt->multisample_mode && !context.record.color_surface.downscale) {
        // using MSAA without downscaling, emulate this as best as we can by multiplying the width and height of the render target by 2
        rt->width *= 2;
        rt->height *= 2;
    }

    SceGxmDepthStencilSurface *ds_surface_fin = &context.record.depth_stencil_surface;
    // if the depth-stencil buffer is not backed by memory or we don't read nor write it to memory, use the transient attachment instead
    if ((!ds_surface_fin->depth_data && !ds_surface_fin->stencil_data)
        || (!ds_surface_fin->force_load && !ds_surface_fin->force_store)) {
        ds_surface_fin = nullptr;
    }

    VKState &state = context.state;
    state.surface_cache.set_render_target(rt);

    context.start_recording(true);

    if (features.use_mask_bit) {
        const bool initialized = rt->mask.layout != vkutil::ImageLayout::Undefined;
        vk::ImageMemoryBarrier mask_barrier{
            .srcAccessMask = initialized ? vk::AccessFlagBits::eColorAttachmentWrite | vk::AccessFlagBits::eShaderRead : vk::AccessFlags(),
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = initialized ? vk::ImageLayout::eGeneral : vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eTransferDstOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = rt->mask.image,
            .subresourceRange = vkutil::color_subresource_range
        };
        context.render_cmd.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput | vk::PipelineStageFlagBits::eFragmentShader,
            vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, mask_barrier);
        const float initial_mask = context.record.depth_stencil_surface.mask ? 1.0f : 0.0f;
        rt->mask_may_reject = initial_mask == 0.0f;
        const vk::ClearColorValue mask_clear{
            .float32 = std::array<float, 4>{ initial_mask, initial_mask, initial_mask, initial_mask }
        };
        context.render_cmd.clearColorImage(rt->mask.image, vk::ImageLayout::eTransferDstOptimal, mask_clear, vkutil::color_subresource_range);
        mask_barrier.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
        mask_barrier.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite;
        mask_barrier.oldLayout = vk::ImageLayout::eTransferDstOptimal;
        mask_barrier.newLayout = vk::ImageLayout::eGeneral;
        context.render_cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eColorAttachmentOutput, {}, {}, {}, mask_barrier);
        rt->mask.layout = vkutil::ImageLayout::StorageImage;
    }

    bool force_load = context.record.depth_stencil_surface.force_load;
    bool force_store = context.record.depth_stencil_surface.force_store;
    if (ds_surface_fin == nullptr) {
        // no memory backing the depth stencil
        force_load = false;
        force_store = false;
    }
    if (context.state.features.support_shader_interlock || features.use_mask_bit)
        // Preserve depth/stencil when a mask update splits the scene.
        force_store = true;
    context.current_render_pass = context.state.pipeline_cache.retrieve_render_pass(vk_format, force_load, force_store, color_surface_fin == nullptr);
    context.initial_render_pass = context.current_render_pass;
    context.initial_depth_stencil_clear = force_load ? vk::ImageAspectFlags() : vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
    if (context.state.features.support_shader_interlock)
        // also retrieve / create the shader interlock pass
        context.current_shader_interlock_pass = context.state.pipeline_cache.retrieve_render_pass(vk_format, true, true, color_surface_fin == nullptr, true);

    Framebuffer &framebuffer = state.surface_cache.retrieve_framebuffer_handle(mem, color_surface_fin, ds_surface_fin, context.current_render_pass, context.current_shader_interlock_pass, context.current_color_view, context.current_ds_view);
    context.current_framebuffer = framebuffer.standard;
    context.current_shader_interlock_framebuffer = framebuffer.shader_interlock;
    context.current_color_base_image = framebuffer.base_image;

    // make sure we are not keeping any texture from the previous pass
    // (textures can be still bound even though they are not used)
    context.last_vert_texture_count = ~0;
    context.last_frag_texture_count = ~0;
    for (int i = 0; i < 16; i++) {
        context.vertex_textures[i].sampler = nullptr;
        context.fragment_textures[i].sampler = nullptr;
    }

    context.is_first_scene_draw = true;
    context.initialized_macroblocks = 0;
    context.last_macroblock_x = ~0;
    context.last_macroblock_y = ~0;
    context.ignore_macroblock = false;
}

#ifdef SENRAN_PORT
namespace senran_gpuprof {
static void scene_begin(VKContext &c, VKState &state);
static void scene_end(VKContext &c, VKState &state);
} // namespace senran_gpuprof
#endif

void VKContext::start_recording(bool first_in_scene) {
    if (is_recording) {
        LOG_ERROR("Attempt to start recording while already recording");
        return;
    }

    if (render_target == nullptr) {
        LOG_ERROR("Recording started without a set command buffer");
        return;
    }

    if (render_target->last_used_frame != state.frame_timestamp) {
        // reset idx if we are in a new frame
        render_target->cmd_buffer_idx = 0;
        render_target->last_used_frame = state.frame_timestamp;
    }

    // safety check
    if (render_target->cmd_buffer_idx == render_target->cmd_buffers[state.current_frame_idx].size()) {
        LOG_WARN_ONCE("Render Target is using more scenes per frame than what was planned!");

        // add additional cmd buffers, fences and semaphores
        vk::CommandBufferAllocateInfo cmd_buffer_info{
            .commandPool = state.frame().render_pool,
            .commandBufferCount = 1
        };
        render_target->cmd_buffers[state.current_frame_idx].push_back(state.device.allocateCommandBuffers(cmd_buffer_info)[0]);

        cmd_buffer_info.commandPool = state.frame().prerender_pool;
        render_target->pre_cmd_buffers[state.current_frame_idx].push_back(state.device.allocateCommandBuffers(cmd_buffer_info)[0]);

        // we only use one fence per scene anyway
        vk::FenceCreateInfo fence_info{};
        // make sure the next fence used is the one we created (but only if this is the first recording of the scene)
        auto fence_insert_it = render_target->fences.begin() + render_target->fence_idx;
        if (!first_in_scene)
            fence_insert_it++;
        render_target->fences.insert(fence_insert_it, state.device.createFence(fence_info));
    }

    if (next_fence == nullptr) {
        next_fence = render_target->fences[render_target->fence_idx];
        // only increase the fence index if we used the previous one
        render_target->fence_idx = (render_target->fence_idx + 1) % render_target->fences.size();
    }

    render_cmd = render_target->cmd_buffers[state.current_frame_idx][render_target->cmd_buffer_idx];
    prerender_cmd = render_target->pre_cmd_buffers[state.current_frame_idx][render_target->cmd_buffer_idx];
    render_target->cmd_buffer_idx++;

    vk::CommandBufferBeginInfo begin_info{
        .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit
    };
    render_cmd.begin(begin_info);
    prerender_cmd.begin(begin_info);
#ifdef SENRAN_PORT
    senran_gpuprof::scene_begin(*this, state);
#endif

    is_recording = true;

    // set all the dynamic state here
    render_cmd.setViewport(0, viewport);
    render_cmd.setScissor(0, scissor);
    sync_depth_bias(*this);
    sync_point_line_width(*this, true);
    sync_stencil_func(*this, false);
    if (record.two_sided == SCE_GXM_TWO_SIDED_ENABLED) {
        sync_stencil_func(*this, true);
    }
}

// we only need one descriptor per scene, so this does not need to be too big
static constexpr uint32_t DESCRIPTOR_PACK_SIZE = 16;

static vk::DescriptorSet retrieve_color_descriptor(VKState &state, FrameDescriptor &frame_descriptor) {
    if (frame_descriptor.descriptors_idx < frame_descriptor.sets.size())
        return frame_descriptor.sets[frame_descriptor.descriptors_idx++];

    // we have no more frame descriptor available, create a bunch of new one for this specific layout
    // the type depends on the way we read it
    std::vector<vk::DescriptorPoolSize> pool_sizes{ { .type = state.features.support_shader_interlock ? vk::DescriptorType::eStorageImage : vk::DescriptorType::eInputAttachment,
        .descriptorCount = DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING } };
    if (state.features.use_mask_bit) {
        if (state.features.support_shader_interlock) {
            pool_sizes[0].descriptorCount *= 2;
            pool_sizes.push_back({ vk::DescriptorType::eInputAttachment, DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING });
        } else
            pool_sizes.push_back({ vk::DescriptorType::eStorageImage, DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING });
    }

    vk::DescriptorPoolCreateInfo descriptor_pool_info{
        .maxSets = DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING
    };
    descriptor_pool_info.setPoolSizes(pool_sizes);

    vk::DescriptorPool descriptor_pool = state.device.createDescriptorPool(descriptor_pool_info);
    state.frame_descriptor_pools.push_back(descriptor_pool);

    // allocate all the descriptor sets
    const vk::DescriptorSetLayout set_layout = state.pipeline_cache.attachments_layout;
    std::vector<vk::DescriptorSetLayout> layouts(DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING, set_layout);
    vk::DescriptorSetAllocateInfo descr_set_info{
        .descriptorPool = descriptor_pool
    };
    descr_set_info.setSetLayouts(layouts);
    auto descriptor_sets = state.device.allocateDescriptorSets(descr_set_info);

    // distribute them among all frames
    for (int frame_idx = 0; frame_idx < MAX_FRAMES_RENDERING; frame_idx++) {
        FrameDescriptor &frame_descr = state.frames[frame_idx].color_descriptor;

        // insert DESCRIPTOR_PACK_SIZE in each frame descriptor
        auto descr_it = descriptor_sets.begin() + frame_idx * DESCRIPTOR_PACK_SIZE;
        frame_descr.sets.insert(frame_descr.sets.end(), descr_it, descr_it + DESCRIPTOR_PACK_SIZE);
    }

    return frame_descriptor.sets[frame_descriptor.descriptors_idx++];
}

#ifdef SENRAN_PORT
// Pengukuran waktu GPU per render pass (timestamp query), dikelompokkan per ukuran target render; dilaporkan tiap 600 frame.
namespace senran_gpuprof {
constexpr uint32_t MAXP = 128;
struct Slot {
    vk::QueryPool pool;
    uint32_t used = 0;
    bool open = false;
    uint32_t w[MAXP], h[MAXP], draws[MAXP];
    uint32_t scenes = 0;       // scene yang sudah mulai/selesai dicatat (pasangan timestamp di 2*MAXP + 2*i)
    bool scene_open = false;
};
constexpr uint32_t MAXS = 16;
struct Agg { uint32_t w, h; uint64_t ns, passes, draws; };
static Slot slots[MAX_FRAMES_RENDERING];
static Agg agg[24];
static unsigned agg_n = 0;
static uint64_t frames = 0, total_ns = 0, total_passes = 0, total_span_ns = 0, total_frame_ns = 0, total_scene_ns = 0, total_scenes = 0;
static int supported = -1;
static double period = 1.0;

static bool check(VKState &state) {
    if (supported < 0) {
        const vk::PhysicalDeviceLimits limits = state.physical_device.getProperties().limits;
        supported = limits.timestampComputeAndGraphics && limits.timestampPeriod > 0.0f;
        period = limits.timestampPeriod;
#ifdef __SWITCH__
        // NVK melaporkan 1 ns, padahal satu tik GPU Tegra X1 = 625/384 ns. Bila driver kelak melaporkan nilai benar, jangan dikali lagi.
        if (period == 1.0)
            period = 625.0 / 384.0;
#endif
        std::fprintf(stderr, "[gpu] timestamp query %s (periode %.2f ns)\n", supported ? "didukung" : "tidak didukung", period);
    }
    return supported > 0;
}

struct Iv { uint64_t a, b; };
static Iv scene_ring[128], comp_ring[128];
static uint32_t scene_n = 0, comp_n = 0;

bool ts_supported(VKState &state) { return check(state); }
// composite layar (awal, akhir) dalam tick GPU; dibaca saat image swapchain dipakai ulang
void note_composite(uint64_t t0, uint64_t t1) { comp_ring[comp_n++ % 128] = { t0, t1 }; }

static void draw_sample_begin(VKContext &c, VKState &state);
static void draw_baseline(VKContext &c, VKState &state);
static void draw_sample_collect(VKState &state);
static void scene_begin(VKContext &c, VKState &state) {
    if (!check(state))
        return;
    Slot &s = slots[state.current_frame_idx];
    if (s.scene_open)
        return;
    if (!s.pool) {
        const vk::QueryPoolCreateInfo info{ .queryType = vk::QueryType::eTimestamp, .queryCount = 2 * MAXP + 2 * MAXS };
        s.pool = state.device.createQueryPool(info);
    }
    if (s.scenes >= MAXS)
        return;
    if (s.scenes == 0)
        c.prerender_cmd.resetQueryPool(s.pool, 0, 2 * MAXP + 2 * MAXS);
    if (s.scenes == 0)
        draw_sample_begin(c, state);
    c.prerender_cmd.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, s.pool, 2 * MAXP + 2 * s.scenes);
    s.scene_open = true;
}

static void scene_end(VKContext &c, VKState &state) {
    Slot &s = slots[state.current_frame_idx];
    if (!s.scene_open)
        return;
    c.render_cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, s.pool, 2 * MAXP + 2 * s.scenes + 1);
    s.scenes++;
    s.scene_open = false;
}

static void pass_begin(VKContext &c, VKState &state, uint32_t w, uint32_t h) {
    if (!check(state))
        return;
    Slot &s = slots[state.current_frame_idx];
    if (s.open || s.used >= MAXP)
        return;
    if (!s.pool || !s.scene_open)
        return;
    draw_baseline(c, state);
    c.render_cmd.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, s.pool, s.used * 2);
    s.w[s.used] = w;
    s.h[s.used] = h;
    s.draws[s.used] = static_cast<uint32_t>(senran_perf::draws.load());
    s.open = true;
}

static void pass_end(VKContext &c, VKState &state) {
    Slot &s = slots[state.current_frame_idx];
    if (!s.open)
        return;
    c.render_cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, s.pool, s.used * 2 + 1);
    s.draws[s.used] = static_cast<uint32_t>(senran_perf::draws.load()) - s.draws[s.used];
    s.used++;
    s.open = false;
}

// Sampel waktu GPU per draw (satu frame tiap 600): timestamp setelah tiap draw, dikelompokkan per hash shader fragment.
constexpr uint32_t MAXD = 1024;
#ifdef SENRAN_SIM
constexpr uint64_t SENRAN_SAMPLE_EVERY = 100; // simulasi hanya beberapa frame per detik
#else
constexpr uint64_t SENRAN_SAMPLE_EVERY = 600;
#endif
static vk::QueryPool dpool;
static bool d_active = false, d_done = false;
static uint32_t d_slot = 0, d_n = 0;
static uint32_t d_vh[MAXD], d_fh[MAXD], d_idx[MAXD];
static vk::QueryPool d_px_pool; // piksel yang lolos uji depth per draw, hanya pada frame sampel
static bool d_px_open = false;
static uint64_t d_frame_counter = 0;

static void draw_sample_begin(VKContext &c, VKState &state) {
    if (d_active)
        return;
    if (++d_frame_counter % SENRAN_SAMPLE_EVERY != SENRAN_SAMPLE_EVERY / 2)
        return;
    if (!dpool) {
        const vk::QueryPoolCreateInfo info{ .queryType = vk::QueryType::eTimestamp, .queryCount = MAXD };
        dpool = state.device.createQueryPool(info);
        d_px_pool = state.device.createQueryPool({ .queryType = vk::QueryType::eOcclusion, .queryCount = MAXD });
    }
    c.prerender_cmd.resetQueryPool(dpool, 0, MAXD);
    c.prerender_cmd.resetQueryPool(d_px_pool, 0, MAXD);
    d_active = true;
    d_slot = state.current_frame_idx;
    d_n = 0;
}

// baseline di awal pass (vh = fh = 0) agar draw pertama punya titik awal
static void draw_baseline(VKContext &c, VKState &state) {
    if (!d_active || d_slot != state.current_frame_idx || d_n >= MAXD)
        return;
    c.render_cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, dpool, d_n);
    d_vh[d_n] = 0;
    d_fh[d_n] = 0;
    d_idx[d_n] = 0;
    // kueri yang tidak dipakai tetap harus berisi, supaya pembacaan hasil tidak menunggu
    c.render_cmd.beginQuery(d_px_pool, d_n, {});
    c.render_cmd.endQuery(d_px_pool, d_n);
    d_n++;
}

void draw_pixels_begin(VKContext &c, VKState &state) {
    if (!d_active || d_slot != state.current_frame_idx || d_n >= MAXD)
        return;
    c.render_cmd.beginQuery(d_px_pool, d_n, state.physical_device_features.occlusionQueryPrecise ? vk::QueryControlFlagBits::ePrecise : vk::QueryControlFlags{});
    d_px_open = true;
}

void draw_note(VKContext &c, VKState &state, uint32_t vh, uint32_t fh, uint32_t indices) {
    if (!d_active || d_slot != state.current_frame_idx || d_n >= MAXD || !d_px_open)
        return;
    c.render_cmd.endQuery(d_px_pool, d_n);
    d_px_open = false;
    d_idx[d_n] = indices;
    c.render_cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, dpool, d_n);
    d_vh[d_n] = vh;
    d_fh[d_n] = fh;
    d_n++;
}

// dipanggil dari collect() saat slot sampel sudah selesai di GPU
static void draw_sample_collect(VKState &state) {
    if (!d_active || d_slot != state.current_frame_idx)
        return;
    d_active = false;
    if (d_n < 2)
        return;
    static uint64_t ts[MAXD];
    if (state.device.getQueryPoolResults(dpool, 0, d_n, sizeof(uint64_t) * d_n, ts, 8, vk::QueryResultFlagBits::e64) != vk::Result::eSuccess)
        return;
    static uint64_t px[MAXD];
    const bool has_px = state.device.getQueryPoolResults(d_px_pool, 0, d_n, sizeof(uint64_t) * d_n, px, 8, vk::QueryResultFlagBits::e64) == vk::Result::eSuccess;
    struct Row { uint32_t fh; uint64_t ns; uint32_t n; uint64_t idx, px, ns_zero; uint32_t n_zero; };
    static Row rows[64];
    unsigned nr = 0;
    uint64_t total = 0;
    for (uint32_t i = 1; i < d_n; i++) {
        if (d_fh[i] == 0 || ts[i] < ts[i - 1])
            continue;
        const uint64_t ns = static_cast<uint64_t>(double(ts[i] - ts[i - 1]) * period);
        if (ns > 100000000ull)
            continue;
        total += ns;
        unsigned k = 0;
        while (k < nr && rows[k].fh != d_fh[i])
            k++;
        if (k == nr) {
            if (nr == 64)
                continue;
            rows[nr++] = { d_fh[i], 0, 0, 0, 0, 0, 0 };
        }
        rows[k].ns += ns;
        rows[k].n++;
        rows[k].idx += d_idx[i];
        if (has_px) {
            rows[k].px += px[i];
            if (px[i] == 0) {
                rows[k].ns_zero += ns;
                rows[k].n_zero++;
            }
        }
    }
    if (has_px) {
        // waktu, indeks, dan piksel per shader: dari sini terlihat biaya per vertex, per piksel, atau per draw
        // disusun dulu lalu ditulis sekali: tiap fprintf ke SD memakan milidetik dan ~70 baris membuat sentakan 250-300 ms
        std::string out;
        char row[256];
        uint64_t all_idx = 0, all_px = 0, all_zero_ns = 0, all_zero = 0;
        for (unsigned k = 0; k < nr; k++) {
            all_idx += rows[k].idx;
            all_px += rows[k].px;
            all_zero_ns += rows[k].ns_zero;
            all_zero += rows[k].n_zero;
            std::snprintf(row, sizeof row, "[gpu-biaya] %08x ms=%.2f draw=%u indeks=%llu piksel=%llu | tanpa-piksel: draw=%u ms=%.2f\n", rows[k].fh, double(rows[k].ns) / 1e6,
                rows[k].n, (unsigned long long)rows[k].idx, (unsigned long long)rows[k].px, rows[k].n_zero, double(rows[k].ns_zero) / 1e6);
            out += row;
        }
        std::snprintf(row, sizeof row, "[gpu-biaya] jumlah ms=%.2f draw=%u indeks=%llu piksel=%llu | tanpa-piksel: draw=%llu ms=%.2f\n", double(total) / 1e6, d_n,
            (unsigned long long)all_idx, (unsigned long long)all_px, (unsigned long long)all_zero, double(all_zero_ns) / 1e6);
        out += row;
        std::fwrite(out.data(), 1, out.size(), stderr);
    }
    char line[900];
    int n = std::snprintf(line, sizeof line, "[gpu-draw] satu frame, %u draw, total %.1f ms (awalan hash fragment: ms/jumlah draw):", d_n, double(total) / 1e6);
    for (int top = 0; top < 10 && n < 800; top++) {
        unsigned b = nr;
        for (unsigned k = 0; k < nr; k++)
            if (rows[k].ns && (b == nr || rows[k].ns > rows[b].ns)) b = k;
        if (b == nr)
            break;
        n += std::snprintf(line + n, sizeof line - n, " %08x=%.1f/%u", rows[b].fh, double(rows[b].ns) / 1e6, rows[b].n);
        rows[b].ns = 0;
    }
    std::fprintf(stderr, "%s\n", line);
}

// frame slot yang dipakai ulang sudah selesai di GPU (fence ditunggu): ambil hasilnya
struct LastPass { uint32_t w, h, draws; float ms; };
static LastPass last_pass[24];
static uint32_t last_n = 0;
static void collect(VKState &state) {
    if (supported <= 0)
        return;
    draw_sample_collect(state);
    Slot &s = slots[state.current_frame_idx];
    if (s.scenes == 0 || s.scene_open || !s.pool) {
        s.used = 0; s.scenes = 0; s.scene_open = false;
        return;
    }
    uint64_t ts[2 * MAXP], ts2[2 * MAXS];
    const auto res0 = s.used ? state.device.getQueryPoolResults(s.pool, 0, s.used * 2, sizeof(ts), ts, 8, vk::QueryResultFlagBits::e64)
                             : vk::Result::eSuccess;
    const auto res2 = state.device.getQueryPoolResults(s.pool, 2 * MAXP, s.scenes * 2, sizeof(ts2), ts2, 8, vk::QueryResultFlagBits::e64);
    const auto res = (res0 == vk::Result::eSuccess && res2 == vk::Result::eSuccess) ? vk::Result::eSuccess : vk::Result::eNotReady;
    if (res == vk::Result::eSuccess) {
        // seluruh pekerjaan GPU scene (prerender: unggahan/barrier, pass, sampai akhir scene): dari awal scene pertama sampai akhir scene terakhir
        uint64_t f0 = ~0ull, f1 = 0, busy = 0;
        for (uint32_t i = 0; i < s.scenes; i++) {
            const uint64_t b = ts2[2 * i], e = ts2[2 * i + 1];
            if (e < b)
                continue;
            f0 = std::min(f0, b);
            f1 = std::max(f1, e);
            busy += static_cast<uint64_t>(double(e - b) * period);
        }
        if (f1 > f0 && static_cast<uint64_t>(double(f1 - f0) * period) < 1000000000ull) {
            scene_ring[scene_n++ % 128] = { f0, f1 };
            total_frame_ns += static_cast<uint64_t>(double(f1 - f0) * period);
            total_scene_ns += busy;
            total_scenes += s.scenes;
        }
        // rentang GPU satu frame: dari awal pass pertama sampai akhir pass terakhir (selisihnya dengan jumlah pass = barrier, clear, transfer, jeda)
        uint64_t first = ~0ull, last = 0;
        for (uint32_t i = 0; i < s.used; i++) {
            if (ts[i * 2 + 1] < ts[i * 2])
                continue;
            first = std::min(first, ts[i * 2]);
            last = std::max(last, ts[i * 2 + 1]);
        }
        if (last > first) {
            const uint64_t span = static_cast<uint64_t>(double(last - first) * period);
            if (span < 1000000000ull)
                total_span_ns += span;
        }
        {
            // urutan pass satu frame (frame terakhir yang terbaca), dicetak tiap 600 frame
            last_n = 0;
            for (uint32_t i = 0; i < s.used && last_n < 24; i++) {
                if (ts[i * 2 + 1] < ts[i * 2]) continue;
                last_pass[last_n++] = { s.w[i], s.h[i], s.draws[i], static_cast<float>(double(ts[i * 2 + 1] - ts[i * 2]) * period / 1e6) };
            }
        }
        for (uint32_t i = 0; i < s.used; i++) {
            if (ts[i * 2 + 1] < ts[i * 2])
                continue;
            const uint64_t ns = static_cast<uint64_t>(double(ts[i * 2 + 1] - ts[i * 2]) * period);
            if (ns > 1000000000ull)
                continue;
            unsigned k = 0;
            while (k < agg_n && !(agg[k].w == s.w[i] && agg[k].h == s.h[i])) k++;
            if (k == agg_n) {
                if (agg_n == 24) continue;
                agg[agg_n++] = { s.w[i], s.h[i], 0, 0, 0 };
            }
            agg[k].ns += ns;
            agg[k].passes++;
            agg[k].draws += s.draws[i];
            total_ns += ns;
            total_passes++;
        }
        frames++;
    }
    s.used = 0;
    s.scenes = 0;
    if (frames >= 600) {
        char line[1100];
        int n = std::snprintf(line, sizeof line, "[gpu] %llu frame: render pass/frame=%.1f GPU ms/frame=%.1f rentang-GPU ms/frame=%.1f (di luar pass %.1f) | per ukuran target (ms/frame, pass/frame, draw/frame):",
            (unsigned long long)frames, double(total_passes) / frames, double(total_ns) / 1e6 / frames, double(total_span_ns) / 1e6 / frames,
            double(total_span_ns > total_ns ? total_span_ns - total_ns : 0) / 1e6 / frames);
        for (int top = 0; top < 6 && n < 800; top++) {
            unsigned best = agg_n;
            for (unsigned k = 0; k < agg_n; k++)
                if (agg[k].ns && (best == agg_n || agg[k].ns > agg[best].ns)) best = k;
            if (best == agg_n) break;
            n += std::snprintf(line + n, sizeof line - n, " %ux%u=%.1f/%.1f/%.0f", agg[best].w, agg[best].h,
                double(agg[best].ns) / 1e6 / frames, double(agg[best].passes) / frames, double(agg[best].draws) / frames);
            agg[best].ns = 0;
        }
        {
            char pl[900];
            int pn = std::snprintf(pl, sizeof pl, "[gpu] urutan pass satu frame (ukuran draw ms):");
            for (uint32_t i = 0; i < last_n && pn < 820; i++)
                pn += std::snprintf(pl + pn, sizeof pl - pn, " %ux%u/%u/%.1f", last_pass[i].w, last_pass[i].h, last_pass[i].draws, last_pass[i].ms);
            std::fprintf(stderr, "%s\n", pl);
        }
        {
            // composite layar terhadap scene: jeda sebelum (scene terakhir -> awal composite) dan sesudah (akhir composite -> scene berikut)
            double ex = 0, ga = 0, gb = 0;
            unsigned nc = 0, na = 0, nb = 0;
            const uint32_t cn = std::min<uint32_t>(comp_n, 128), sn = std::min<uint32_t>(scene_n, 128);
            for (uint32_t i = 0; i < cn; i++) {
                const Iv c = comp_ring[i];
                if (c.b <= c.a)
                    continue;
                nc++;
                ex += double(c.b - c.a) * period;
                uint64_t best_end = 0, best_start = ~0ull;
                for (uint32_t j = 0; j < sn; j++) {
                    const Iv sc = scene_ring[j];
                    if (sc.b <= c.a && sc.b > best_end) best_end = sc.b;
                    if (sc.a >= c.b && sc.a < best_start) best_start = sc.a;
                }
                if (best_end && double(c.a - best_end) * period < 1e9) { ga += double(c.a - best_end) * period; na++; }
                if (best_start != ~0ull && double(best_start - c.b) * period < 1e9) { gb += double(best_start - c.b) * period; nb++; }
            }
            n += std::snprintf(line + n, sizeof line - n, " | composite: eksekusi=%.2f ms, jeda scene->composite=%.2f ms, jeda composite->scene=%.2f ms (n=%u)",
                nc ? ex / 1e6 / nc : 0.0, na ? ga / 1e6 / na : 0.0, nb ? gb / 1e6 / nb : 0.0, nc);
        }
        n += std::snprintf(line + n, sizeof line - n, " | scene: %.1f/frame, awal-scene-pertama..akhir-scene-terakhir=%.1f ms/frame, jumlah-scene=%.1f ms/frame",
            double(total_scenes) / frames, double(total_frame_ns) / 1e6 / frames, double(total_scene_ns) / 1e6 / frames);
        std::snprintf(line + n, sizeof line - n, "\n");
        std::fputs(line, stderr);
        agg_n = 0; frames = 0; total_ns = 0; total_passes = 0; total_span_ns = 0; total_frame_ns = 0; total_scene_ns = 0; total_scenes = 0;
    }
}
} // namespace senran_gpuprof
#endif

void VKContext::start_render_pass(bool create_descriptor_set, bool maskupdate) {
    if (in_renderpass) {
        LOG_ERROR("Starting render pass while already in render pass");
        return;
    }

    if (!is_recording)
        start_recording();

    vk::ImageAspectFlags macroblock_clear;
    if (!maskupdate && state.features.use_mask_bit && render_target->has_macroblock_sync && !ignore_macroblock) {
        // Only the first pass may discard the attachment; later new blocks need a local clear.
        const uint16_t macroblock_bit = 1U << (last_macroblock_x + 4 * last_macroblock_y);
        is_first_scene_draw = (initialized_macroblocks & macroblock_bit) == 0;
        const bool first_macroblock = initialized_macroblocks == 0;
        current_render_pass = first_macroblock ? initial_render_pass : state.pipeline_cache.retrieve_render_pass(current_color_format, true, true, !record.color_surface.data);
        if (is_first_scene_draw && !first_macroblock)
            macroblock_clear = initial_depth_stencil_clear;
        initialized_macroblocks |= macroblock_bit;
    }

    curr_renderpass_info = vk::RenderPassBeginInfo{
        .renderPass = maskupdate ? state.pipeline_cache.retrieve_mask_render_pass() : current_render_pass,
        .framebuffer = maskupdate ? render_target->mask_framebuffer : current_framebuffer
    };

    if (render_target->has_macroblock_sync && !ignore_macroblock) {
        // set the render area to the correct macroblock
        curr_renderpass_info.renderArea = vk::Rect2D{
            .offset = {
                last_macroblock_x * render_target->macroblock_width,
                last_macroblock_y * render_target->macroblock_height },
            .extent = { render_target->macroblock_width, render_target->macroblock_height }
        };
    } else {
        curr_renderpass_info.renderArea = vk::Rect2D{
            .offset = { 0, 0 },
            .extent = { render_target->width, render_target->height }
        };
    }

    // only the depth-stencil attachment may be clear if not force loaded
    std::array<vk::ClearValue, 2> curr_clear_values{};
    curr_clear_values[1].depthStencil = vk::ClearDepthStencilValue{
        .depth = record.depth_stencil_surface.background_depth,
        .stencil = record.depth_stencil_surface.stencil
    };
    if (!maskupdate)
        curr_renderpass_info.setClearValues(curr_clear_values);
#ifdef SENRAN_PORT
    senran_gpuprof::pass_begin(*this, state, render_target->width, render_target->height);
#endif
    render_cmd.beginRenderPass(curr_renderpass_info, vk::SubpassContents::eInline);
    if (macroblock_clear && curr_renderpass_info.renderArea.extent.width && curr_renderpass_info.renderArea.extent.height) {
        const vk::ClearAttachment clear{ .aspectMask = macroblock_clear, .clearValue = curr_clear_values[1] };
        const vk::ClearRect rect{ .rect = curr_renderpass_info.renderArea, .layerCount = 1 };
        render_cmd.clearAttachments(clear, rect);
    }

    // set the renderpass info ready in case we need to switch between classic and framebuffer fetch usage
    curr_renderpass_info.setClearValues(nullptr);
    last_draw_was_framebuffer_fetch = false;

    refresh_pipeline = true;
    current_pipeline = nullptr;
    in_renderpass = true;
    in_maskupdate_pass = maskupdate;

    if (!create_descriptor_set)
        return;

    // update the rendertarget descriptor set
    rendertarget_set = retrieve_color_descriptor(state, state.frame().color_descriptor);

    // update descriptor set for the whole scene with the color attachment
    vk::DescriptorImageInfo descr_color_info{
        .sampler = nullptr,
        .imageView = state.features.support_shader_interlock ? current_color_base_image->view : current_color_view,
        .imageLayout = vk::ImageLayout::eGeneral,
    };

    const vk::DescriptorType input_type = state.features.support_shader_interlock ? vk::DescriptorType::eStorageImage : vk::DescriptorType::eInputAttachment;
    vk::WriteDescriptorSet write_descr{
        .dstSet = rendertarget_set,
        .dstBinding = 0,
        .dstArrayElement = 0,
        .descriptorType = input_type,
    };
    write_descr.setImageInfo(descr_color_info);
    state.device.updateDescriptorSets(write_descr, {});

    if (state.features.use_mask_bit) {
        vk::DescriptorImageInfo mask_info{
            .imageView = render_target->mask.view,
            .imageLayout = vk::ImageLayout::eGeneral
        };
        write_descr.dstBinding = 1;
        write_descr.descriptorType = vk::DescriptorType::eStorageImage;
        write_descr.setImageInfo(mask_info);
        state.device.updateDescriptorSets(write_descr, {});
        if (state.features.support_shader_interlock) {
            const vk::DescriptorImageInfo input_info{
                .imageView = current_color_view,
                .imageLayout = vk::ImageLayout::eGeneral
            };
            write_descr.dstBinding = 2;
            write_descr.descriptorType = vk::DescriptorType::eInputAttachment;
            write_descr.setImageInfo(input_info);
            state.device.updateDescriptorSets(write_descr, {});
        }
    }
}

void VKContext::stop_render_pass() {
    if (!in_renderpass) {
        LOG_ERROR("Stopping render pass while not in render pass");
        return;
    }

    // do this before ending the render pass
    end_visibility_query();

    render_cmd.endRenderPass();
#ifdef SENRAN_PORT
    senran_gpuprof::pass_end(*this, state);
#endif

    in_renderpass = false;
    in_maskupdate_pass = false;
}

void VKContext::begin_visibility_query() {
    constexpr uint32_t queries_per_pool = 256;
    const uint32_t slot = static_cast<uint32_t>(visibility_queries.size() % queries_per_pool);
    if (slot == 0) {
        const vk::QueryPoolCreateInfo info{ .queryType = vk::QueryType::eOcclusion, .queryCount = queries_per_pool };
        visibility_query_pools.push_back(state.device.createQueryPool(info));
        prerender_cmd.resetQueryPool(visibility_query_pools.back(), 0, queries_per_pool);
    }
    const auto pool = visibility_query_pools.back();
    visibility_queries.push_back({ current_visibility_buffer, static_cast<uint32_t>(current_query_idx), is_query_op_increment, pool, slot });
    const vk::QueryControlFlags flags = (is_query_op_increment && state.physical_device_features.occlusionQueryPrecise)
        ? vk::QueryControlFlagBits::ePrecise
        : vk::QueryControlFlags();
    render_cmd.beginQuery(pool, slot, flags);
    is_in_query = true;
}

void VKContext::end_visibility_query() {
    if (!is_in_query)
        return;
    const auto &query = visibility_queries.back();
    render_cmd.endQuery(query.pool, query.slot);
    is_in_query = false;
}

void VKContext::resolve_visibility_queries() {
    if (visibility_queries.empty())
        return;

    if (!visibility_pipeline) {
        const auto code = shader::create_visibility_reduce_shader();
        const vk::ShaderModuleCreateInfo shader_info{ .codeSize = code.size() * sizeof(uint32_t), .pCode = code.data() };
        visibility_shader = state.device.createShaderModule(shader_info);
        const vk::DescriptorSetLayoutBinding binding{ 0, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eCompute };
        vk::DescriptorSetLayoutCreateInfo descriptor_info{};
        descriptor_info.setBindings(binding);
        visibility_descriptor_layout = state.device.createDescriptorSetLayout(descriptor_info);
        const vk::PushConstantRange constants{ vk::ShaderStageFlagBits::eCompute, 0, 2 * sizeof(uint32_t) };
        vk::PipelineLayoutCreateInfo layout_info{};
        layout_info.setSetLayouts(visibility_descriptor_layout);
        layout_info.setPushConstantRanges(constants);
        visibility_pipeline_layout = state.device.createPipelineLayout(layout_info);
        const vk::ComputePipelineCreateInfo pipeline_info{
            .stage = { .stage = vk::ShaderStageFlagBits::eCompute, .module = visibility_shader, .pName = "main" },
            .layout = visibility_pipeline_layout
        };
        const auto result = state.device.createComputePipeline(nullptr, pipeline_info);
        if (result.result != vk::Result::eSuccess) {
            LOG_ERROR("Cannot create visibility reduction pipeline: {}", vk::to_string(result.result));
            throw std::runtime_error("Cannot create visibility reduction pipeline");
        }
        visibility_pipeline = result.value;
    }

    std::map<std::pair<Address, uint32_t>, std::vector<const VisibilityQuery *>> groups;
    for (const auto &query : visibility_queries)
        groups[{ query.buffer->address, query.index }].push_back(&query);

    const vk::DeviceSize result_offset = visibility_queries.size() * 2 * sizeof(uint32_t);
    const vk::DeviceSize size = result_offset + groups.size() * 4 * sizeof(uint32_t);
    if (size > state.physical_device_properties.limits.maxStorageBufferRange) {
        LOG_ERROR("Visibility reduction requires {} bytes, exceeding the GPU storage buffer range", size);
        throw std::runtime_error("Visibility reduction exceeds GPU storage buffer range");
    }
    vkutil::Buffer scratch(size);
    scratch.init_buffer(vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc);

    const vk::DescriptorPoolSize pool_size{ vk::DescriptorType::eStorageBuffer, 1 };
    vk::DescriptorPoolCreateInfo pool_info{ .maxSets = 1 };
    pool_info.setPoolSizes(pool_size);
    auto descriptor_pool = state.device.createDescriptorPool(pool_info);
    vk::DescriptorSetAllocateInfo allocation{ .descriptorPool = descriptor_pool };
    allocation.setSetLayouts(visibility_descriptor_layout);
    const auto descriptor = state.device.allocateDescriptorSets(allocation)[0];
    const vk::DescriptorBufferInfo buffer_info{ scratch.buffer, 0, size };
    vk::WriteDescriptorSet write{ .dstSet = descriptor, .dstBinding = 0, .descriptorType = vk::DescriptorType::eStorageBuffer };
    write.setBufferInfo(buffer_info);
    state.device.updateDescriptorSets(write, {});

    uint32_t cursor = 0;
    vk::DeviceSize header_offset = result_offset;
    for (const auto &[key, queries] : groups) {
        const std::array<uint32_t, 2> header{ cursor, static_cast<uint32_t>(queries.size()) };
        render_cmd.updateBuffer(scratch.buffer, header_offset, sizeof(header), header.data());
        auto &buffer = *queries.front()->buffer;
        const auto previous_scene = buffer.result_scenes.find(key.second);
        if (previous_scene != buffer.result_scenes.end() && previous_scene->second == gxm_scene_id) {
            const vk::BufferCopy copy{ buffer.buffer_offset + key.second * sizeof(uint32_t), header_offset + 8, sizeof(uint32_t) };
            render_cmd.copyBuffer(buffer.gpu_buffer, scratch.buffer, copy);
        } else {
            const uint32_t zero = 0;
            render_cmd.updateBuffer(scratch.buffer, header_offset + 8, sizeof(zero), &zero);
        }
        buffer.result_scenes[key.second] = gxm_scene_id;
        header_offset += 4 * sizeof(uint32_t);
        for (const auto *query : queries) {
            const uint32_t increment = query->increment;
            render_cmd.updateBuffer(scratch.buffer, cursor * 8 + 4, sizeof(increment), &increment);
            render_cmd.copyQueryPoolResults(query->pool, query->slot, 1, scratch.buffer, cursor * 8,
                sizeof(uint32_t), vk::QueryResultFlagBits::eWait);
            ++cursor;
        }
    }
    const vk::MemoryBarrier input_barrier{ .srcAccessMask = vk::AccessFlagBits::eTransferWrite, .dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite };
    render_cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader, {}, input_barrier, {}, {});
    render_cmd.bindPipeline(vk::PipelineBindPoint::eCompute, visibility_pipeline);
    render_cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, visibility_pipeline_layout, 0, descriptor, {});
    const std::array<uint32_t, 2> constants{ static_cast<uint32_t>(result_offset / sizeof(uint32_t)), static_cast<uint32_t>(groups.size()) };
    render_cmd.pushConstants(visibility_pipeline_layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(constants), constants.data());
    render_cmd.dispatch((constants[1] + 63) / 64, 1, 1);
    const vk::MemoryBarrier output_barrier{ .srcAccessMask = vk::AccessFlagBits::eShaderWrite, .dstAccessMask = vk::AccessFlagBits::eTransferRead };
    render_cmd.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eTransfer, {}, output_barrier, {}, {});
    vk::DeviceSize offset = result_offset + 3 * sizeof(uint32_t);
    for (const auto &[key, queries] : groups) {
        const auto &buffer = *queries.front()->buffer;
        const vk::BufferCopy copy{ offset, buffer.buffer_offset + key.second * sizeof(uint32_t), sizeof(uint32_t) };
        render_cmd.copyBuffer(scratch.buffer, buffer.gpu_buffer, copy);
        visibility_sync_ranges.push_back({ buffer.address + key.second * uint32_t{ 4 }, sizeof(uint32_t) });
        offset += 4 * sizeof(uint32_t);
    }
    const vk::MemoryBarrier destination_barrier{ .srcAccessMask = vk::AccessFlagBits::eTransferWrite, .dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite };
    render_cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eAllCommands, {}, destination_barrier, {}, {});
    state.frame().destroy_queue.add_buffer(scratch);
    state.frame().destroy_queue.add(descriptor_pool);
    for (auto &pool : visibility_query_pools)
        state.frame().destroy_queue.add(pool);
    visibility_query_pools.clear();
    visibility_queries.clear();
}

void VKContext::stop_recording(const SceGxmNotification &notif1, const SceGxmNotification &notif2, bool submit) {
    if (!is_recording) {
        LOG_ERROR("Stopping recording while not recording");
        return;
    }

    if (in_renderpass)
        stop_render_pass();

    resolve_visibility_queries();

    ColorSurfaceCacheInfo *surface_info = nullptr;
    if (state.features.enable_memory_mapping && !state.disable_surface_sync && submit)
        surface_info = state.surface_cache.perform_surface_sync();

#ifdef SENRAN_PORT
    senran_gpuprof::scene_end(*this, state);
#endif
    prerender_cmd.end();
    render_cmd.end();

    // the prerender cmd must be submitted before the render cmd, the pipeline barriers do the rest
    cmdbuffers_to_submit.push_back(prerender_cmd);
    cmdbuffers_to_submit.push_back(render_cmd);

    render_cmd = nullptr;
    prerender_cmd = nullptr;
    is_recording = false;

    if (!submit)
        return;

    if (render_target->multisample_mode && !record.color_surface.downscale) {
        // revert changes made in set_context
        render_target->width /= 2;
        render_target->height /= 2;
    }

    vk::Fence fence = next_fence;
    next_fence = nullptr;

    vk::SubmitInfo submit_info{};
    submit_info.setCommandBuffers(cmdbuffers_to_submit);

    {
        std::lock_guard<std::mutex> lock(state.queue_mutex);
        state.general_queue.submit(submit_info, fence);
    }
    cmdbuffers_to_submit.clear();
    state.frame().rendered_fences.push_back(fence);
    // the ring buffers (info uniforms in every mode) release this work's data once the fence signals
    if (fence)
        pending_submissions.push_back({ fence, ring_heads() });
    info_blocks_stale = true;

    if (state.features.enable_memory_mapping) {
        // send it to the wait queue
        state.request_queue.push(FenceWaitRequest{ fence });

        if (state.mapping_method == MappingMethod::DoubleBuffer) {
            // sync all the visibility buffers
            for (const auto &range : visibility_sync_ranges)
                state.request_queue.push(range);

            // we must sync the two buffers
            if (surface_info && surface_info->need_buffer_sync)
                state.request_queue.push(BufferSyncRequest{ surface_info->data.address(), static_cast<uint32_t>(surface_info->total_bytes) });
        }

        if (surface_info && surface_info->need_post_surface_sync) {
            state.request_queue.push(PostSurfaceSyncRequest{ surface_info });
        }

        if (notif1.address || notif2.address) {
            // notifications last
            NotificationRequest request = {
                .notifications = { notif1, notif2 },
            };
            state.request_queue.push(request);
        }
    }
    visibility_sync_ranges.clear();
}

void VKContext::check_for_macroblock_change(bool is_draw) {
    if (!render_target->has_macroblock_sync)
        return;

    if (!ignore_macroblock && (scissor.extent.width > render_target->macroblock_width || scissor.extent.height > render_target->macroblock_height)) {
        // flower does not specify a scissor adapted to the current macroblock
        // so fallback to the slow path (one scene per draw, can't really do better)
        // TODO: with the feedback loop extension we can do better
        ignore_macroblock = true;
        // in this case we must load and store the depth stencil each time
        current_render_pass = state.pipeline_cache.retrieve_render_pass(current_color_format, true, true, !record.color_surface.data);
    }

    // use the scissor to know in which macroblock we are
    uint16_t curr_macroblock_x = scissor.offset.x / render_target->macroblock_width;
    uint16_t curr_macroblock_y = scissor.offset.y / render_target->macroblock_height;

    if ((ignore_macroblock && is_draw) || curr_macroblock_x != last_macroblock_x || curr_macroblock_y != last_macroblock_y) {
        // we changed the current macroblock, restart the renderpass
        last_macroblock_x = curr_macroblock_x;
        last_macroblock_y = curr_macroblock_y;

        if (in_renderpass) {
            if (state.features.use_texture_viewport) {
                // no need to copy the texture after this renderpass
                stop_render_pass();
            } else {
                SceGxmNotification empty_notification{};
                stop_recording(empty_notification, empty_notification, false);
                start_recording();
                scene_timestamp++;
            }
        }
    }
}

void VKContext::release_completed_submissions(const std::vector<vk::Fence> &fences) {
    while (!pending_submissions.empty()
        && std::ranges::find(fences, pending_submissions.front().fence) != fences.end()) {
        release_rings(pending_submissions.front().heads);
        pending_submissions.pop_front();
    }
}

bool VKContext::wait_oldest_submission() {
    if (pending_submissions.empty())
        return false;
    const PendingSubmission oldest = pending_submissions.front();
    pending_submissions.pop_front();
    SENRAN_WAIT(WAIT_RING);
    if (state.device.waitForFences(oldest.fence, VK_TRUE, std::numeric_limits<uint64_t>::max()) != vk::Result::eSuccess) {
        // the GPU may still read this data, keep it
        LOG_ERROR("Could not wait for a submission fence to free ring buffer space");
        return true;
    }
    release_rings(oldest.heads);
    return true;
}

void new_frame(VKContext &context) {
    VKState &state = context.state;
    if (state.features.enable_memory_mapping) {
        FrameDoneRequest request = { state.frame_timestamp };
        state.request_queue.push(request);

        state.surface_cache.clear_surfaces_changed();
    }

    state.frame_timestamp++;
    state.current_frame_idx = state.frame_timestamp % MAX_FRAMES_RENDERING;

    vk::Device device = state.device;
    FrameObject &frame = state.frame();

    // wait on all fences still present to make sure
    if (!frame.rendered_fences.empty()) {
        // wait for the fences, then reset them

        if (state.features.enable_memory_mapping) {
            // this will underflow for the first MAX_FRAMES_RENDERING frames
            // but that's not an issue as frame.rendered_fences will be empty
            uint64_t previous_frame_timestamp = state.frame_timestamp - MAX_FRAMES_RENDERING;

            // the wait is done by the wait thread
            std::unique_lock<std::mutex> lock(state.new_frame_mutex);
            state.new_frame_condv.wait(lock, [&]() {
                return state.last_frame_waited >= previous_frame_timestamp;
            });
        } else {
            SENRAN_WAIT(WAIT_FRAME);
            auto result = device.waitForFences(frame.rendered_fences, VK_TRUE, std::numeric_limits<uint64_t>::max());
            if (result != vk::Result::eSuccess) {
                LOG_ERROR("Could not wait for fences.");
                assert(false);
                return;
            }
        }

        // these submissions are done: release their ring data before their fences get reset and reused
        // (every context, they share the fences of the frame)
        for (VKContext *other : state.contexts)
            other->release_completed_submissions(frame.rendered_fences);

        // reset the fences in both case (the wait thread does not do that as they can still be used)
        device.resetFences(frame.rendered_fences);
        frame.rendered_fences.clear();
    }

#ifdef SENRAN_PORT
    senran_gpuprof::collect(state);
#endif
    device.resetCommandPool(frame.prerender_pool);
    device.resetCommandPool(frame.render_pool);

    // set the position in the used descriptor queue back to the beginning
    for (int i = 0; i < 16; i++) {
        frame.vert_descriptors[i].descriptors_idx = 0;
        frame.frag_descriptors[i].descriptors_idx = 0;
    }
    frame.color_descriptor.descriptors_idx = 0;

    // deferred destruction of the objects
    frame.destroy_queue.destroy_objects();

    context.last_vert_texture_count = ~0;
    context.last_frag_texture_count = ~0;

    frame.frame_timestamp = state.frame_timestamp;
}

void signal_sync_object(VKState &state, SceGxmSyncObject *sync_object, uint32_t timestamp) {
    assert(state.features.enable_memory_mapping);

    SyncSignalRequest request{
        .sync = sync_object,
        .timestamp = timestamp
    };
    state.request_queue.push(request);
}

} // namespace renderer::vulkan
