// frame_vulkan.cpp — FrameHost Switch untuk jalur Vulkan (NVK, SDK Mesa Horizon BO2): permukaan VK_NN_vi_surface di atas NWindow.
// FrameHost satu-satunya (OpenGL sudah dihapus). Juga menyediakan fungsi pencatat yang dipanggil SceGxm.cpp dan batch.cpp. Belum dikompilasi/diuji.
#include <renderer/frame_host.h>
#include <switch.h>
#include <senran_perf.h>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include <vulkan/vulkan_vi.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <vector>

// SDK Mesa Horizon (rilis BO2): libvulkan.a statis mengekspor vkGetInstanceProcAddr publik; alias asm menghindari bentrok nama dengan dispatcher vulkan.hpp
extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name) __asm__("vkGetInstanceProcAddr");

namespace {
const uint64_t app_began_ns = armTicksToNs(armGetSystemTick());
std::atomic<uint32_t> game_frames{ 0 };

class ViSurfaceProvider : public renderer::VulkanSurfaceProvider {
public:
    std::vector<const char *> instance_extensions() const override {
        return { "VK_KHR_surface", "VK_NN_vi_surface" };
    }
    VkSurfaceKHR create_surface(VkInstance instance) const override {
        auto create = reinterpret_cast<PFN_vkCreateViSurfaceNN>(vk_icdGetInstanceProcAddr(instance, "vkCreateViSurfaceNN"));
        if (!create) {
            std::fprintf(stderr, "[vulkan] vkCreateViSurfaceNN tidak ada\n");
            return VK_NULL_HANDLE;
        }
        VkViSurfaceCreateInfoNN info{};
        info.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN;
        info.window = nwindowGetDefault();
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        const VkResult result = create(instance, &info, nullptr, &surface);
        std::fprintf(stderr, "[vulkan] permukaan VI: hasil %d\n", static_cast<int>(result));
        return result == VK_SUCCESS ? surface : VK_NULL_HANDLE;
    }
    void destroy_surface(VkInstance instance, VkSurfaceKHR surface) const override {
        auto destroy = reinterpret_cast<PFN_vkDestroySurfaceKHR>(vk_icdGetInstanceProcAddr(instance, "vkDestroySurfaceKHR"));
        if (destroy)
            destroy(instance, surface, nullptr);
    }
};

class ViFrame : public renderer::FrameHost {
    ViSurfaceProvider provider;
    int width = 1280, height = 720;

public:
    ViFrame() {
        NWindow *window = nwindowGetDefault();
        nwindowSetDimensions(window, width, height);   // sistem menyesuaikan ke layar (handheld/dock)
    }
    renderer::DisplayHandle handle() const override { return std::monostate{}; }
    int drawable_width() const override { return width; }
    int drawable_height() const override { return height; }
    std::vector<std::string> font_dirs() const override { return {}; }
    const renderer::VulkanSurfaceProvider *vulkan_surface_provider() const override { return &provider; }
    bool make_current() override { return true; }
};
} // namespace

renderer::FrameHost *compat_create_frame_host() {
    return new ViFrame();
}

// waktu thread renderer per jenis perintah (ms per frame dilaporkan senran_perf.h)
extern "C" void senran_count_command(int kind, uint64_t ns) {
    if (kind >= 0 && kind < senran_perf::CMD_KINDS) {
        senran_perf::cmd_count[kind]++;
        senran_perf::cmd_ns[kind] += ns;
    }
}
extern "C" void switch_heartbeat(void);   // switch_setup.c: penjaga macet
extern "C" void senran_count_game_frame(void) {
    switch_heartbeat();
    const uint32_t n = game_frames.fetch_add(1) + 1;
    if (n % 300 == 0)
        std::fprintf(stderr, "[vulkan] frame game %u, %.1f detik sejak aplikasi dibuka\n", n,
            (armTicksToNs(armGetSystemTick()) - app_began_ns) / 1e9);
}
extern "C" int senran_graphics_mode(void) { return 0; }
extern "C" void senran_add_wait_ns(uint64_t) {}
