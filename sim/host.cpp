// host.cpp — "Switch tiruan" untuk Linux tanpa layar: permukaan Vulkan headless, tombol dari naskah, config lewat environment.
// Dipakai hanya oleh sim/build.sh; build NRO tidak menyentuh folder ini.
//   SIM_TEKAN="detik:tombol[:lama],..."  tombol heksadesimal (vita-headers ctrl.h) atau lx=/ly=/rx=/ry= 0..255
//   SIM_DETIK=lama simulasi; SIM_CFG="kunci=nilai,..."; SIM_RES=pengali resolusi; SIM_GAMBAR=folder tangkapan layar
#include <renderer/frame_host.h>
#include <senran_perf.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include <dlfcn.h>

// driver perangkat lunak (SwiftShader atau lavapipe) dimuat langsung, tanpa loader Vulkan: SIM_VK=<berkas .so>
extern "C" __attribute__((visibility("hidden"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL sim_vk_proc(VkInstance instance, const char *name) __asm__("vkGetInstanceProcAddr");
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL sim_vk_proc(VkInstance instance, const char *name) {
    static const PFN_vkGetInstanceProcAddr proc = [] {
        void *lib = dlopen(std::getenv("SIM_VK"), RTLD_NOW | RTLD_LOCAL);
        if (!lib) { std::fprintf(stderr, "[sim] SIM_VK gagal: %s\n", dlerror()); std::exit(1); }
        void *f = dlsym(lib, "vk_icdGetInstanceProcAddr");
        return reinterpret_cast<PFN_vkGetInstanceProcAddr>(f ? f : dlsym(lib, "vkGetInstanceProcAddr"));
    }();
    return proc(instance, name);
}

namespace {
const auto began = std::chrono::steady_clock::now();
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); }
std::atomic<uint32_t> game_frames{ 0 };

class HeadlessFrame : public renderer::FrameHost {
public:
    renderer::DisplayHandle handle() const override { return std::monostate{}; }
    int drawable_width() const override { return 1280; }
    int drawable_height() const override { return 720; }
    std::vector<std::string> font_dirs() const override { return {}; }
    const renderer::VulkanSurfaceProvider *vulkan_surface_provider() const override;
    bool make_current() override { return true; }
};

class HeadlessSurface : public renderer::VulkanSurfaceProvider {
public:
    std::vector<const char *> instance_extensions() const override { return { "VK_KHR_surface", "VK_EXT_headless_surface" }; }
    VkSurfaceKHR create_surface(VkInstance instance) const override {
        auto create = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(sim_vk_proc(instance, "vkCreateHeadlessSurfaceEXT"));
        VkHeadlessSurfaceCreateInfoEXT info{ VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT, nullptr, 0 };
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        const VkResult result = create ? create(instance, &info, nullptr, &surface) : VK_ERROR_EXTENSION_NOT_PRESENT;
        std::fprintf(stderr, "[sim] permukaan headless: hasil %d\n", int(result));
        return surface;
    }
    void destroy_surface(VkInstance instance, VkSurfaceKHR surface) const override {
        if (auto destroy = reinterpret_cast<PFN_vkDestroySurfaceKHR>(sim_vk_proc(instance, "vkDestroySurfaceKHR")))
            destroy(instance, surface, nullptr);
    }
} provider;
const renderer::VulkanSurfaceProvider *HeadlessFrame::vulkan_surface_provider() const { return &provider; }
} // namespace

renderer::FrameHost *compat_create_frame_host() { return new HeadlessFrame(); }

extern "C" {
struct HleInput { uint32_t buttons; uint8_t lx, ly, rx, ry, touch; };   // sama dengan hle_sys.c
extern HleInput hle_input_state;

int switch_config(const char *key) {
    static const char *bawaan = "surface_sync=0,zcull=1,parallel=1,scene_stream=1,async_pipeline=1,hash_hemat=1,offscreen_cull=1,perf_report=1";
    const char *own = std::getenv("SIM_CFG");
    for (const char *list : { own, bawaan }) {
        const size_t n = std::strlen(key);
        for (const char *p = list; p && *p; p = std::strchr(p, ',') ? std::strchr(p, ',') + 1 : nullptr)
            if (!std::strncmp(p, key, n) && p[n] == '=')
                return std::atoi(p + n + 1);
    }
    return 0;
}
float switch_config_resolution(void) { const char *r = std::getenv("SIM_RES"); return r ? float(std::atof(r)) : 1.5f; }

void switch_input_poll(void) {
    static std::mutex lock;
    std::lock_guard<std::mutex> g(lock);
    HleInput now{ 0, 128, 128, 128, 128, 0 };
    const double t = seconds();
    for (const char *p = std::getenv("SIM_TEKAN"); p && *p; p = std::strchr(p, ',') ? std::strchr(p, ',') + 1 : nullptr) {
        char *end;
        const double at = std::strtod(p, &end);
        if (*end != ':') continue;
        const char *what = end + 1;
        const char *stop = std::strpbrk(what, ":,");
        const double hold = stop && *stop == ':' ? std::atof(stop + 1) : 0.2;
        if (t < at || t >= at + hold) continue;
        if (!std::strncmp(what, "lx=", 3)) now.lx = std::atoi(what + 3);
        else if (!std::strncmp(what, "ly=", 3)) now.ly = std::atoi(what + 3);
        else if (!std::strncmp(what, "rx=", 3)) now.rx = std::atoi(what + 3);
        else if (!std::strncmp(what, "ry=", 3)) now.ry = std::atoi(what + 3);
        else now.buttons |= uint32_t(std::strtoul(what, nullptr, 16));
    }
    if (now.buttons != hle_input_state.buttons) std::fprintf(stderr, "[pad] %.1f s tombol %x\n", t, now.buttons);
    hle_input_state = now;
}

void senran_count_command(int kind, uint64_t ns) {
    if (kind >= 0 && kind < senran_perf::CMD_KINDS) {
        senran_perf::cmd_count[kind]++;
        senran_perf::cmd_ns[kind] += ns;
    }
}
void senran_count_game_frame(void) {
    const uint32_t n = game_frames.fetch_add(1) + 1;
    if (n == 1 || n % 60 == 0) std::fprintf(stderr, "[sim] frame game %u pada %.1f s\n", n, seconds());
}
int senran_graphics_mode(void) { return 0; }
void senran_add_wait_ns(uint64_t) {}
void switch_report_threads(uint64_t) {}

__attribute__((constructor)) static void sim_begin() {
    setvbuf(stderr, nullptr, _IOLBF, 0);
    const char *limit = std::getenv("SIM_DETIK");
    if (limit)
        std::thread([s = std::atof(limit)] {
            std::this_thread::sleep_for(std::chrono::duration<double>(s));
            std::fprintf(stderr, "[sim] selesai %.0f s, %u frame game\n", s, game_frames.load());
            std::fflush(nullptr);
            _exit(0);
        }).detach();
}
}
