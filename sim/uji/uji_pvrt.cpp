// Membandingkan pengurai PVRTC cepat dengan versi asli, bit per bit, dan mengukur waktunya.
// g++ -std=gnu++20 -O2 -DSENRAN_PORT -ITHIRD_PARTY/vita3k/renderer/include sim/uji/uji_pvrt.cpp -o uji_pvrt
#include "../../THIRD_PARTY/vita3k/renderer/src/texture/pvrt-dec.cpp"
#include <chrono>
#include <cstdio>
#include <random>

int main() {
    std::mt19937 rng(1);
    long tests = 0, bad = 0;
    double t_old = 0, t_new = 0;
    for (int bpp : { 2, 4 })
        for (uint32_t ii : { 0u, 1u })
            for (uint32_t w = bpp == 2 ? 16 : 8; w <= 512; w *= 2)
                for (uint32_t h = 8; h <= 512; h *= 2)
                    for (int kind = 0; kind < 6; kind++) {
                        // jenis: acak penuh; mode 0; mode 1; bit transisi mati; campuran; warna buram
                        std::vector<uint32_t> d(w * h * bpp / 32 + 4);
                        for (size_t i = 0; i < d.size(); i++) {
                            d[i] = rng();
                            if (i & 1) {
                                if (kind == 1) d[i] &= ~1u;
                                if (kind == 2) d[i] |= 1u;
                                if (kind == 3) d[i] &= ~0x8000u;
                                if (kind == 4 && (rng() & 3)) d[i] &= ~0x8001u;
                                if (kind == 5) d[i] |= 0x80000000u;
                            }
                        }
                        std::vector<uint8_t> a(w * h * 4 + 16, 0xCD), b(w * h * 4 + 16, 0xCD);
                        const auto t0 = std::chrono::steady_clock::now();
                        pvr::pvrtcDecompress((const uint8_t *)d.data(), (pvr::Pixel32 *)a.data(), w, h, bpp, ii);
                        const auto t1 = std::chrono::steady_clock::now();
                        pvr::PVRTDecompressPVRTC(d.data(), bpp == 2, w, h, ii, b.data());
                        const auto t2 = std::chrono::steady_clock::now();
                        tests++;
                        if (a != b) {
                            if (!bad) printf("beda: bpp=%d II=%u %ux%u jenis=%d\n", bpp, ii, w, h, kind);
                            bad++;
                        }
                        if (w == 512 && h == 512 && bpp == 2 && ii && kind != 1) {
                            t_old += std::chrono::duration<double, std::milli>(t1 - t0).count();
                            t_new += std::chrono::duration<double, std::milli>(t2 - t1).count();
                        }
                    }
    printf("%ld tekstur, %ld beda | 512x512 PVRTC-II 2bpp: lama %.2f ms, baru %.2f ms\n", tests, bad, t_old / 5, t_new / 5);
}
