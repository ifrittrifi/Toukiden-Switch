// compat.cpp — perekat antara modul SceGxm/renderer Vita3K (GPL-2.0) dan runtime rekompilasi Senran.
// Berisi: MemState di atas MEM + guest heap, KernelState/ThreadState minimal, SceDisplay
// (logika dari Vita3K display.cpp / SceDisplay.cpp), inisialisasi renderer OpenGL.
#include <cstring>
#include <cstdio>
#include <emuenv/state.h>
#include <module/module.h>
#include <display/functions.h>
#include <renderer/functions.h>
#include <renderer/state.h>
#include <renderer/shaders.h>
#include <renderer/frame_host.h>
#include <config/state.h>
#include <ngs/state.h>
#include <util/log.h>
#include <atomic>
#include <condition_variable>
#include <thread>
#include <chrono>

extern "C" {
#include "guest_heap.h"
uint32_t hle_current_thread_uid(void);
uint32_t hle_alloc_guest_stack(uint32_t size);
}

// ------------------------------------------------------------------ memori
Address alloc(MemState &, uint32_t size, const char *, Address) {
    const uint32_t a = gheap_memalign(&g_heap, 4096, size);
    if (a) std::memset(MEM + a, 0, size);
    return a;
}
void free(MemState &, Address address) { gheap_free(&g_heap, address); }
bool is_valid_addr(const MemState &, Address addr) { return addr >= 0x81000000u; }
// Port: tidak ada proteksi halaman → cache tekstur Vita3K memakai hashing (add_protect gagal = false).
bool add_protect(MemState &, Address, const uint32_t, const MemPerm, const ProtectCallback &) { return false; }

// Port: tanpa pemetaan eksternal (memory mapping Vulkan dinonaktifkan) dan nama aplikasi untuk VkApplicationInfo
void add_external_mapping(MemState &, Address, uint32_t, uint8_t *) {}
void remove_external_mapping(MemState &, uint8_t *, uint32_t) {}
extern const char org_name[] = "Toukiden";
extern const char app_name[] = "Toukiden2-Switch";

// ------------------------------------------------------------------ kernel minimal
SceUID compat::current_thread_id() { return static_cast<SceUID>(hle_current_thread_uid()); }

Address ThreadCpu::stack_alloc(uint32_t n) {
    CPU *c = rt_current_cpu();
    c->r[13] = (c->r[13] - n) & ~3u;
    return c->r[13];
}
void ThreadCpu::stack_free(uint32_t n) { CPU *c = rt_current_cpu(); c->r[13] += (n + 3) & ~3u; }

std::optional<uint32_t> ThreadState::call_guest(Address fn, std::initializer_list<uint32_t> args) {
    uint32_t a[8] = {};
    int n = 0;
    for (uint32_t v : args) if (n < 8) a[n++] = v;
    return rt_call_guest(fn, a, n, 0);
}
uint32_t ThreadState::call_and_wait(Address arg) {
    const uint32_t a[1] = { arg };
    return rt_call_guest(entry, a, 1, stack_top);
}
ThreadStateRef KernelState::get_thread(SceUID id) {
    std::lock_guard<std::mutex> g(mutex);
    auto &t = threads[id];
    if (!t) { t = std::make_shared<ThreadState>(); t->id = id; }
    return t;
}
ThreadStateRef KernelState::create_thread(MemState &, const char *name, Ptr<const void> entry, int, int, int stack_size, const void *) {
    std::lock_guard<std::mutex> g(mutex);
    static SceUID next = 0x7F000001;
    auto t = std::make_shared<ThreadState>();
    t->id = next; next += 2;
    t->name = name ? name : "";
    t->entry = entry.address();
    t->stack_top = hle_alloc_guest_stack(stack_size > 0 ? stack_size : 0x40000);
    threads[t->id] = t;
    return t;
}

// SDK eboot: versi 0x03300031 dari sce_process_param (sama pada kedua versi eboot yang sudah diperiksa)
DECL_EXPORT(int, sceKernelGetMainModuleSdkVersion) { return 0x03300031; }

// ------------------------------------------------------------------ SceDisplay (dari Vita3K, disederhanakan)
#define SENRAN_FRAMEBUF_EXT_SIZE 0x1C  // sizeof(SceDisplayFrameBufExt), vita-headers
#if defined(__SWITCH__) || defined(SENRAN_SIM)
extern "C" int switch_config(const char *key);   // switch_setup.c
extern "C" float switch_config_resolution(void);   // switch_setup.c
#endif
static constexpr uint32_t predict_threshold = 3;
static constexpr uint32_t max_expected_swapchain_size = 4;
static std::mutex vblank_mtx;
static std::condition_variable vblank_cv;

static void reset_swapchain_cycle(DisplayState &display, Address sync_object) {
    display.predicted_frames.resize(1);
    display.predicted_frames[0].sync_object = sync_object;
    display.predicted_frame_position = 0;
    display.predicted_cycles_seen = 0;
}

DisplayFrameInfo *predict_next_image(EmuEnvState &emuenv, Address sync_object) {
    auto &display = emuenv.display;
    std::lock_guard<std::mutex> lock(display.display_info_mutex);
    if (display.predicted_cycles_seen >= predict_threshold) {
        display.predicted_frame_position = (display.predicted_frame_position + 1) % display.predicted_frames.size();
        if (display.predicted_frames[display.predicted_frame_position].sync_object != sync_object)
            reset_swapchain_cycle(display, sync_object);
    } else if (display.predicted_cycles_seen >= 1) {
        display.predicted_frame_position = (display.predicted_frame_position + 1) % display.predicted_frames.size();
        if (display.predicted_frame_position == 0)
            display.predicted_cycles_seen++;
        if (display.predicted_frames[display.predicted_frame_position].sync_object != sync_object)
            reset_swapchain_cycle(display, sync_object);
    } else {
        bool has_cycle = false;
        for (size_t idx = 0; idx < display.predicted_frames.size(); idx++) {
            if (display.predicted_frames[idx].sync_object == sync_object) {
                has_cycle = true;
                display.predicted_frames.erase(display.predicted_frames.begin(), display.predicted_frames.begin() + idx);
                display.predicted_frame_position = 0;
                display.predicted_cycles_seen = 1;
                break;
            }
        }
        if (!has_cycle) {
            display.predicted_frame_position++;
            if (display.predicted_frame_position == display.predicted_frames.size()) {
                if (display.predicted_frames.size() == max_expected_swapchain_size)
                    display.predicted_frame_position = 0;
                else
                    display.predicted_frames.resize(display.predicted_frames.size() + 1);
            }
            display.predicted_frames[display.predicted_frame_position].sync_object = sync_object;
        }
    }
    if (display.predicted_cycles_seen >= predict_threshold) {
        auto *frame = new DisplayFrameInfo;
        *frame = display.predicted_frames[display.predicted_frame_position].frame_info;
        return frame;
    }
    return nullptr;
}

void update_prediction(EmuEnvState &emuenv, DisplayFrameInfo &frame) {
    auto &display = emuenv.display;
    std::lock_guard<std::mutex> lock(display.display_info_mutex);
    const Address sync_object = display.current_sync_object;
    if (!display.predicting) {
        display.next_rendered_frame = frame;
        emuenv.renderer->should_display = true;
    }
    for (auto &pred_frame : display.predicted_frames) {
        if (pred_frame.sync_object != sync_object)
            continue;
        if (std::memcmp(&pred_frame.frame_info, &frame, sizeof(DisplayFrameInfo)) == 0)
            return;
        pred_frame.frame_info = frame;
        break;
    }
    if (display.predicting) {
        display.next_rendered_frame = frame;
        emuenv.renderer->should_display = true;
    }
    display.predicted_cycles_seen = std::min(display.predicted_cycles_seen, 1U);
}

static void vblank_thread_fn(EmuEnvState *emuenv) {
    auto &display = emuenv->display;
    while (!display.abort.load()) {
        {
            std::lock_guard<std::mutex> g(vblank_mtx);
            ++display.vblank_count;
            display.vcount_60hz = display.vblank_count.load();
        }
        vblank_cv.notify_all();
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::this_thread::sleep_for(std::chrono::microseconds(16667 - (us % 16667)));
    }
}
void compat_start_vblank(EmuEnvState &emuenv) {
    emuenv.display.vblank_thread = std::make_unique<std::thread>(vblank_thread_fn, &emuenv);
}
// pengukuran (senran_perf.h): total waktu game menunggu vblank (sceDisplayWaitSetFrameBuf*)
std::atomic<uint64_t> senran_vblank_wait_ns{ 0 }, senran_vblank_wait_calls{ 0 };
static void wait_until_vblank(EmuEnvState &emuenv, uint64_t target) {
    const auto t0 = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> l(vblank_mtx);
    vblank_cv.wait(l, [&] { return emuenv.display.vblank_count >= target || emuenv.display.abort.load(); });
    senran_vblank_wait_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
    senran_vblank_wait_calls++;
}

// SceDisplayFrameBuf (vita-headers psp2/display.h): size, base, pitch, pixelformat, width, height (0x18 byte)
struct SceDisplayFrameBufPort { SceSize size; Ptr<void> base; uint32_t pitch, pixelformat, width, height; };
EXPORT(SceInt32, sceDisplaySetFrameBuf, const SceDisplayFrameBufPort *pFrameBuf, int sync) {
    if (!pFrameBuf) return 0;
    // kode error: vita-headers psp2common/display.h; urutan cek mengikuti Vita3K _sceDisplaySetFrameBuf
    if (pFrameBuf->size != 0x18 && pFrameBuf->size != SENRAN_FRAMEBUF_EXT_SIZE) return RET_ERROR(0x80290001);  // INVALID_VALUE
    if (!pFrameBuf->base) return RET_ERROR(0x80290002);                                    // INVALID_ADDR
    if (pFrameBuf->pitch < pFrameBuf->width) return RET_ERROR(0x80290004);                 // INVALID_PITCH
    if (pFrameBuf->pixelformat != 0) return RET_ERROR(0x80290003);                          // INVALID_PIXELFORMAT (A8B8G8R8 = 0)
    if (sync != 0 && sync != 1) return RET_ERROR(0x80290006);                               // INVALID_UPDATETIMING
    if (pFrameBuf->width < 480 || pFrameBuf->height < 272 || pFrameBuf->pitch < 480) return RET_ERROR(0x80290005); // INVALID_RESOLUTION
    DisplayFrameInfo &info = emuenv.display.sce_frame;
    info.base = pFrameBuf->base;
    info.pitch = pFrameBuf->pitch;
    info.pixelformat = static_cast<SceDisplayPixelFormat>(pFrameBuf->pixelformat);
    info.image_size.x = pFrameBuf->width;
    info.image_size.y = pFrameBuf->height;
#ifdef __SWITCH__
    {   // diagnostik: beberapa panggilan pertama, lalu tiap 600
        static unsigned n;
        if (n < 5 || n % 600 == 0)
            std::fprintf(stderr, "[layar] sceDisplaySetFrameBuf #%u base=0x%08x %ux%u pitch=%u\n", n, pFrameBuf->base.address(), pFrameBuf->width, pFrameBuf->height, pFrameBuf->pitch);
        n++;
    }
#endif
    update_prediction(emuenv, info);
    emuenv.display.last_setframe_vblank_count = emuenv.display.vblank_count.load();
    return 0;
}
EXPORT(SceInt32, sceDisplayWaitSetFrameBuf) {
    wait_until_vblank(emuenv, emuenv.display.last_setframe_vblank_count + 1);
    return 0;
}
EXPORT(SceInt32, sceDisplayWaitSetFrameBufMulti, SceUInt vcount) {
    wait_until_vblank(emuenv, emuenv.display.last_setframe_vblank_count + vcount);
    return 0;
}

// ------------------------------------------------------------------ inisialisasi
renderer::FrameHost *compat_create_frame_host();
#define SENRAN_BACKEND renderer::Backend::Vulkan
static EmuEnvState *g_env;
EmuEnvState &g_emuenv() { return *g_env; }

#ifndef SENRAN_COMMIT
#define SENRAN_COMMIT "lokal"
#endif
extern "C" int compat_gxm_init(void) {
    static MemState mem;
    mem.memory = Memory(MEM, [](uint8_t *) {});
    mem.use_page_table = false;
    mem.host_page_size = 4096;
    static Config cfg;
    cfg.hashless_texture_cache = false;   // tanpa proteksi halaman: deteksi perubahan tekstur via hash
#ifdef SENRAN_VULKAN
    cfg.current_config.memory_mapping = "disabled";   // tanpa proteksi halaman: salin data vertex, jangan petakan memori game
    cfg.current_config.high_accuracy = false;
#endif
#if defined(__SWITCH__) || defined(SENRAN_SIM)
    cfg.current_config.resolution_multiplier = switch_config_resolution();
#endif
    static GxmState gxm;
    static KernelState kernel;
    static DisplayState display;
    static IOState io;
    g_env = new EmuEnvState(mem, cfg, gxm, kernel, display, io);
    const char *assets = std::getenv("SENRAN_ASSETS");
    const char *cache = std::getenv("SENRAN_CACHE");
    g_env->static_assets_path = assets ? assets : "THIRD_PARTY/vita3k";
    g_env->cache_path = cache ? cache : "senran_cache";
    g_env->shared_path = g_env->cache_path;
    std::error_code ec;
    fs::create_directories(g_env->cache_path, ec);
    // definisi voice NGS dibuat sekali di awal, seperti Vita3K app_init
    if (!ngs::init(g_env->ngs, mem)) { LOG_ERROR("ngs::init gagal"); return -3; }

    renderer::FrameHost *frame = compat_create_frame_host();
    if (!frame || !frame->make_current()) { LOG_ERROR("konteks GL gagal"); return -1; }
    Root root;
    root.set_static_assets_path(g_env->static_assets_path);
    root.set_cache_path(g_env->cache_path);
    root.set_shared_path(g_env->shared_path);
    root.set_vita_fs_path(g_env->cache_path);
    root.set_log_path(g_env->cache_path);
    if (!renderer::init(*frame, g_env->renderer, SENRAN_BACKEND, cfg, root)) { LOG_ERROR("renderer::init gagal"); return -2; }
    // Di Vita3K nilai-nilai ini diisi aplikasi, bukan renderer::init. Tanpa res_multiplier = 1 semua render target berukuran 0.
    g_env->renderer->res_multiplier = cfg.current_config.resolution_multiplier;
    g_env->renderer->disable_surface_sync = cfg.current_config.disable_surface_sync;
#if defined(__SWITCH__) || defined(SENRAN_SIM)
    // Config::disable_surface_sync bawaan Vita3K = true, tetapi current_config (yang dipakai di sini) bawaannya false.
    // Dalam mode "CPU menunggu renderer tiap scene", sinkron surface membuat setiap scene menunggu GPU selesai.
    g_env->renderer->disable_surface_sync = !switch_config("surface_sync");
#endif
    g_env->renderer->stretch_the_display_area = false;
    g_env->renderer->fullscreen_hd_res_pixel_perfect = false;
    g_env->renderer->should_display = false;
    frame->make_current();   // siapkan frame host
    g_env->renderer->set_app("PCSE00940", "eboot.bin");   // folder cache/log shader
    g_env->renderer->late_init(cfg, io.title_id, mem);
    {
        // Muat cache shader dan pipeline dari sesi sebelumnya; tanpa ini semua shader diterjemahkan ulang tiap game
        // dibuka. Cache dibuang bila versinya berbeda karena penerjemah shader bisa sudah berubah.
        // Versi cache, bukan tanggal build: cache dipakai ulang antar build. NAIKKAN angka ini hanya bila kode yang
        // menerjemahkan shader atau membentuk pipeline berubah (THIRD_PARTY/vita3k/shader, renderer/vulkan/pipeline_cache,
        // pembuatan SPIR-V); perubahan profiler, log, HLE, atau input tidak perlu.
        static const char build_stamp[] = "shader-cache-v1";
        const fs::path stamp_path = g_env->renderer->shaders_path / "build.txt";
        char old_stamp[64] = {};
        if (FILE *f = std::fopen(stamp_path.string().c_str(), "r")) {
            const size_t got = std::fread(old_stamp, 1, sizeof old_stamp - 1, f);
            old_stamp[got] = 0;
            std::fclose(f);
        }
        // penanda build di log: tanggal kompilasi dan versi perilaku (simpan-cache=15s sejak kompilasi pertama)
        LOG_INFO("Build: commit {} | {} {} | simpan-cache=15s-pertama | profil-composite=ya", SENRAN_COMMIT, __DATE__, __TIME__);
        const bool new_build = std::strcmp(old_stamp, build_stamp) != 0;
        if (new_build) {
            fs::remove_all(g_env->renderer->shaders_path, ec);
            LOG_INFO("Cache shader: versi baru, dibuat dari awal");
        } else {
            const bool loaded = renderer::get_shaders_cache_hashs(*g_env->renderer);
            LOG_INFO("Cache shader: {} ({} entri)", loaded ? "dimuat" : "belum ada", g_env->renderer->shaders_cache_hashs.size());
            // berkas shader dibaca dari SD di sela frame logo dan menu, bukan sekaligus saat masuk peta
            g_env->renderer->precompile_queue = g_env->renderer->shaders_cache_hashs;
            g_env->renderer->precompile_requested = loaded;
        }
        // ditulis sesudah pemuatan: pemuatan menghapus folder kalau fitur GPU berbeda
        fs::create_directories(g_env->renderer->shaders_path, ec);
        if (FILE *f = std::fopen(stamp_path.string().c_str(), "w")) {
            std::fputs(build_stamp, f);
            std::fclose(f);
        }
    }
    g_env->renderer->set_screen_filter(cfg.current_config.screen_filter);
    g_env->renderer->set_anisotropic_filtering(cfg.current_config.anisotropic_filtering);
    frame->done_current();
    renderer::start_render_thread(*g_env->renderer, display, gxm, mem, cfg);
    compat_start_vblank(*g_env);
    LOG_INFO("GXM/renderer siap: {}", std::string(g_env->renderer->get_gpu_name()));
    return 0;
}
