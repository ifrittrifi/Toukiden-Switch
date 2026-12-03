// senran_fps.h — penghitung FPS di layar, sama dengan a8nx64 (Asphalt 8 Switch) dan Pes2017-Switch:
// digit tujuh segmen hijau di kotak hitam pada (8, 8); digit 12x20 dengan goresan 4 piksel pada tinggi 720,
// diskalakan mengikuti tinggi layar; frame dihitung per setengah detik. Dipakai oleh jalur OpenGL dan Vulkan.
// Belum dikompilasi/diuji.
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>

extern "C" int switch_config(const char *key);   // switch_setup.c

struct SenranFpsRect { int x, y, w, h; bool green; };   // y dari atas layar

inline bool senran_fps_enabled() {
    static const bool on = switch_config("fps_counter") != 0;
    return on;
}

// satu frame game sampai ke layar; mengembalikan angka FPS yang ditampilkan
inline uint32_t senran_fps_tick() {
    static std::chrono::steady_clock::time_point since{};
    static uint32_t frames = 0, shown = 0;
    const auto now = std::chrono::steady_clock::now();
    if (since == std::chrono::steady_clock::time_point{}) since = now;
    frames++;
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - since).count();
    if (elapsed >= 500000) {
        shown = static_cast<uint32_t>((uint64_t(frames) * 1000000ull + uint64_t(elapsed) / 2) / uint64_t(elapsed));
        frames = 0;
        since = now;
    }
    return shown;
}

// isi `out` (minimal 24 elemen) dengan kotak hitam lalu segmen hijau; mengembalikan jumlahnya (0 bila tak muat)
inline int senran_fps_rects(uint32_t fps, uint32_t width, uint32_t height, SenranFpsRect *out) {
    int scale = static_cast<int>((height * 10 + 360) / 720);
    if (scale < 10) scale = 10;
    const int w = 12 * scale / 10, h = 20 * scale / 10;
    const int t = std::max(1, 4 * scale / 10), gap = 4 * scale / 10, pad = 3 * scale / 10;
    const int mid = (h - t) / 2;
    static const uint8_t seg[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
    fps = std::min<uint32_t>(fps, 999);
    int digits[3], n = 0;
    if (fps >= 100) digits[n++] = static_cast<int>(fps / 100);
    if (fps >= 10) digits[n++] = static_cast<int>(fps / 10 % 10);
    digits[n++] = static_cast<int>(fps % 10);
    const int box_w = n * (w + gap) - gap + 2 * pad, box_h = h + 2 * pad;
    constexpr int x0 = 8, y0 = 8;
    if (static_cast<uint32_t>(x0 + box_w) > width || static_cast<uint32_t>(y0 + box_h) > height) return 0;
    int c = 0;
    out[c++] = { x0, y0, box_w, box_h, false };
    for (int i = 0; i < n; i++) {
        const int x = x0 + pad + i * (w + gap), y = y0 + pad, m = seg[digits[i]];
        if (m & 1)  out[c++] = { x, y, w, t, true };
        if (m & 2)  out[c++] = { x + w - t, y, t, mid + t, true };
        if (m & 4)  out[c++] = { x + w - t, y + mid, t, h - mid, true };
        if (m & 8)  out[c++] = { x, y + h - t, w, t, true };
        if (m & 16) out[c++] = { x, y + mid, t, h - mid, true };
        if (m & 32) out[c++] = { x, y, t, mid + t, true };
        if (m & 64) out[c++] = { x, y + mid, w, t, true };
    }
    return c;
}
