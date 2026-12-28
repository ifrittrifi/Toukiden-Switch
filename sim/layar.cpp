// layar.cpp — tangkapan layar dan catatan waktu per frame, dipanggil thread renderer (batch.cpp, hanya build simulasi)
#include <display/state.h>
#include <renderer/state.h>
#include <senran_perf.h>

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
    // SIM_TERANG=<mulai detik>: catat terang rata-rata tiap frame (mengukur lama layar hitam dalam jumlah frame)
    static const double bright_from = std::getenv("SIM_TERANG") ? std::atof(std::getenv("SIM_TERANG")) : 1e9;
    static unsigned frame = 0;
    frame++;
    if (now >= bright_from) {
        uint32_t w = 0, h = 0;
        const std::vector<uint32_t> im = state.dump_frame(display, w, h);
        uint64_t sum = 0;
        for (const uint32_t p : im)
            sum += (p & 255) + ((p >> 8) & 255) + ((p >> 16) & 255);
        std::fprintf(stderr, "[terang] frame=%u detik=%.2f nilai=%.1f swap=%u draw=%llu\n", frame, now, im.empty() ? -1.0 : double(sum) / (3.0 * im.size()),
            senran_perf::swap_total.load(), (unsigned long long)senran_perf::draws.load());
    }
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
