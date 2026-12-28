// layar.cpp — tangkapan layar dan catatan waktu per frame, dipanggil thread renderer (batch.cpp, hanya build simulasi)
#include <display/state.h>
#include <renderer/state.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

void sim_after_frame(renderer::State &state, DisplayState &display) {
    static const char *dir = std::getenv("SIM_GAMBAR");
    static const double every = std::getenv("SIM_JEDA") ? std::atof(std::getenv("SIM_JEDA")) : 5.0;
    static const auto began = std::chrono::steady_clock::now();
    static double next = 0;
    static unsigned count = 0;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    if (!dir || now < next)
        return;
    next = now + every;
    uint32_t width = 0, height = 0;
    const std::vector<uint32_t> image = state.dump_frame(display, width, height);
    if (image.empty())
        return;
    char path[512];
    std::snprintf(path, sizeof path, "%s/%04u_%05.0fs.ppm", dir, count++, now);
    if (FILE *f = std::fopen(path, "wb")) {
        std::fprintf(f, "P6\n%u %u\n255\n", width, height);
        std::string row(width * 3, 0);
        for (uint32_t y = 0; y < height; y++) {
            for (uint32_t x = 0; x < width; x++) {
                const uint32_t p = image[y * width + x];
                row[x * 3] = char(p); row[x * 3 + 1] = char(p >> 8); row[x * 3 + 2] = char(p >> 16);
            }
            std::fwrite(row.data(), 1, row.size(), f);
        }
        std::fclose(f);
        std::fprintf(stderr, "[sim] gambar %s\n", path);
    }
}
