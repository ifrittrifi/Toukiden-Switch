// senran_perf.h — pengukuran performa ringan (mengikuti panduan pemetaan pemborosan PES 2017): laporan berkala tiap 600 swap
// dan catatan lonjakan (selang antar-swap > 70 ms). Dihitung: draw, draw yang dilewati (pipeline belum siap), jumlah dan
// ms tunggu fence per jenis. Opsi config: perf_report (aktif bawaan). Belum dikompilasi/diuji.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>

extern "C" int switch_config(const char *key);   // switch_setup.c
extern "C" uint64_t hle_delay_ns, hle_delay_calls;
namespace ngs { extern std::atomic<uint64_t> senran_ngs_wait_ns, senran_ngs_wait_calls, senran_ngs_upd_ns, senran_ngs_upd_calls; }
extern "C" void hle_delay_report(double frames);   // hle_kernel.c: total jeda DelayThread semua thread game
extern std::atomic<uint64_t> senran_vblank_wait_ns, senran_vblank_wait_calls;   // compat.cpp: menunggu vblank
#if defined(__SWITCH__) || defined(SENRAN_SIM)
extern "C" void switch_report_threads(uint64_t window_ns);   // beban CPU per thread (switch_setup.c)
#endif

namespace senran_perf {

enum Wait { WAIT_SLOT, WAIT_RING, WAIT_FRAME, WAIT_SURFACE, WAIT_TEXTURE, WAIT_ACQUIRE, WAIT_QLOCK, WAIT_PRESENT, WAIT_KINDS };
inline const char *const wait_name[WAIT_KINDS] = { "slot-layar", "ring", "frame", "surface", "tekstur", "acquire-layar", "kunci-antrean", "submit+present" };

enum { CMD_KINDS = 7 };
inline const char *const cmd_name[CMD_KINDS] = { "draw", "state", "context", "sync-surface", "tunggu-sync", "transfer", "lain" };
inline std::atomic<uint64_t> cmd_count[CMD_KINDS], cmd_ns[CMD_KINDS];   // thread renderer: waktu per jenis perintah
// thread game, jalur sceGxmDraw: uniform+program / tekstur+indeks / salinan vertex / renderer::draw
enum Hle { HLE_UNIFORM, HLE_TEXTURE_INDEX, HLE_VERTEX, HLE_DRAW, HLE_KINDS };
inline const char *const hle_name[HLE_KINDS] = { "uniform", "tekstur+indeks", "vertex", "draw" };
inline std::atomic<uint64_t> hle_ns[HLE_KINDS];
struct HleTimer {
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    void mark(Hle kind) {
        const auto now = std::chrono::steady_clock::now();
        hle_ns[kind] += std::chrono::duration_cast<std::chrono::nanoseconds>(now - last).count();
        last = now;
    }
};
// hash ulang tekstur yang sudah ada di tembolok (thread renderer)
// [0] semua, [1] tekstur yang sudah di-hash pada frame yang sama (bisa dihemat kalau isinya tidak berubah)
inline std::atomic<uint64_t> tex_hash_count[2], tex_hash_bytes[2], tex_hash_ns[2], tex_hash_changed[2];
// tembolok tekstur: unggahan, entri yang dibuang karena penuh, dan tekstur buangan yang diminta lagi
inline std::atomic<uint64_t> tex_hash_skipped;   // hash ulang yang dilewati hash_hemat
inline std::atomic<uint64_t> tex_uploads, tex_upload_bytes, tex_upload_ns, tex_evictions, tex_reloads;
inline std::atomic<uint64_t> gpu_alloc_count, gpu_alloc_bytes, gpu_alloc_ns;   // vkAllocateMemory (driver mengosongkan seluruh blok)
inline std::atomic<uint64_t> pipe_count, pipe_ns, spirv_ns;   // pembuatan pipeline Vulkan dan modul shader (rincian LONJAKAN)
inline std::atomic<uint32_t> swap_total{ 0 };   // jumlah swap sejak mulai (pipeline sinkron selama startup)
inline std::atomic<uint64_t> draws{ 0 }, skipped{ 0 };
inline std::atomic<uint64_t> offscreen_tested{ 0 }, offscreen_culled{ 0 };   // offscreen_cull.h
inline std::atomic<uint64_t> wait_count[WAIT_KINDS], wait_ns[WAIT_KINDS];

inline bool enabled() {
    static const bool on = switch_config("perf_report") != 0;
    return on;
}

struct ScopedWait {
    Wait kind;
    std::chrono::steady_clock::time_point t0;
    explicit ScopedWait(Wait k) : kind(k), t0(enabled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}
    ~ScopedWait() {
        if (t0 == std::chrono::steady_clock::time_point{}) return;
        wait_count[kind]++;
        wait_ns[kind] += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
    }
};

struct Snap { uint64_t draws, skipped, wc[WAIT_KINDS], wn[WAIT_KINDS], cn[CMD_KINDS], hn[HLE_KINDS], pc, pn, sn, tc, tn, ac, ab, an; };
inline Snap snap() {
    Snap s{ draws.load(), skipped.load(), {}, {}, {}, {} };
    for (int i = 0; i < WAIT_KINDS; i++) { s.wc[i] = wait_count[i].load(); s.wn[i] = wait_ns[i].load(); }
    for (int i = 0; i < CMD_KINDS; i++) s.cn[i] = cmd_ns[i].load();
    for (int i = 0; i < HLE_KINDS; i++) s.hn[i] = hle_ns[i].load();
    s.pc = pipe_count.load(); s.pn = pipe_ns.load(); s.sn = spirv_ns.load();
    s.tc = tex_uploads.load(); s.tn = tex_upload_ns.load();
    s.ac = gpu_alloc_count.load(); s.ab = gpu_alloc_bytes.load(); s.an = gpu_alloc_ns.load();
    return s;
}

// dipanggil sekali per swap layar (thread render)
inline void swap_tick() {
    // dihitung juga saat perf_report=false: dipakai pipeline async dan hash_hemat
    swap_total.fetch_add(1, std::memory_order_relaxed);
    if (!enabled()) return;
    using clk = std::chrono::steady_clock;
    static clk::time_point last{}, win_start{};
    static Snap win_snap{}, last_snap{};
    static uint32_t swaps = 0, spikes = 0, since_spike = 1000;
    static double recent[4] = {};
    static uint32_t ridx = 0;
    const auto now = clk::now();
    const Snap cur = snap();
    if (last == clk::time_point{}) { last = win_start = now; win_snap = last_snap = cur; return; }
    const double ms = std::chrono::duration<double, std::milli>(now - last).count();
    last = now;
    recent[ridx++ & 3] = ms;
    swaps++;
    since_spike++;
    static uint32_t slow = 0;   // semua frame lambat, termasuk yang tidak dicetak karena berdekatan
    static double slow_ms = 0;
    if (ms > 70.0) { slow++; slow_ms += ms; }
    if (ms > 70.0 && spikes < 60 && since_spike >= 10) {
        spikes++;
        since_spike = 0;
        const double avg = (recent[0] + recent[1] + recent[2] + recent[3]) / 4.0;
        double wait_ms = 0;
        for (int i = 0; i < WAIT_KINDS; i++) wait_ms += double(cur.wn[i] - last_snap.wn[i]) / 1e6;
        std::fprintf(stderr, "[perf] LONJAKAN %.0f ms (rata2 4 swap %.0f) draw=%llu dilewati=%llu tunggu-fence=%.0f ms swap#%u\n", ms, avg,
                     (unsigned long long)(cur.draws - last_snap.draws), (unsigned long long)(cur.skipped - last_snap.skipped), wait_ms, swaps);
        std::fprintf(stderr, "[lonjakan] sejak mulai: %u frame >70ms, jumlah %.0f ms | frame ini: pipeline=%llu/%.0fms modul-shader=%.0fms tekstur=%llu/%.0fms alokasi=%llu/%.1fMB/%.0fms | renderer: draw=%.0f state=%.0f context=%.0f sync-surface=%.0f ms\n",
                     slow, slow_ms, (unsigned long long)(cur.pc - last_snap.pc), double(cur.pn - last_snap.pn) / 1e6, double(cur.sn - last_snap.sn) / 1e6,
                     (unsigned long long)(cur.tc - last_snap.tc), double(cur.tn - last_snap.tn) / 1e6,
                     (unsigned long long)(cur.ac - last_snap.ac), double(cur.ab - last_snap.ab) / 1048576.0, double(cur.an - last_snap.an) / 1e6, double(cur.cn[0] - last_snap.cn[0]) / 1e6,
                     double(cur.cn[1] - last_snap.cn[1]) / 1e6, double(cur.cn[2] - last_snap.cn[2]) / 1e6, double(cur.cn[3] - last_snap.cn[3]) / 1e6);
    }
    last_snap = cur;
    if (swaps % 100 == 0) {
        static uint32_t slow_last = 0;
        if (slow != slow_last) std::fprintf(stderr, "[lonjakan] swap#%u: %u frame >70ms sejak mulai, jumlah %.0f ms\n", swaps, slow, slow_ms);
        slow_last = slow;
    }
    if (swaps % 600 == 0) {
        const double sec = std::chrono::duration<double>(now - win_start).count();
        char line[1024];
        int n = std::snprintf(line, sizeof line, "[perf] swap#%u fps=%.1f ms/frame=%.1f draw/frame=%.0f dilewati/frame=%.1f | tunggu:", swaps, 600.0 / sec,
                              sec * 1000.0 / 600.0, double(cur.draws - win_snap.draws) / 600.0, double(cur.skipped - win_snap.skipped) / 600.0);
        for (int i = 0; i < WAIT_KINDS && n < 600; i++)
            n += std::snprintf(line + n, sizeof line - n, " %s=%.1fms", wait_name[i], double(cur.wn[i] - win_snap.wn[i]) / 1e6 / 600.0);
        n += std::snprintf(line + n, sizeof line - n, " | thread-renderer ms/frame:");
        double busy = 0;
        for (int i = 0; i < CMD_KINDS && n < 700; i++) {
            const double ms = double(cur.cn[i] - win_snap.cn[i]) / 1e6 / 600.0;
            busy += ms;
            n += std::snprintf(line + n, sizeof line - n, " %s=%.1f", cmd_name[i], ms);
        }
        n += std::snprintf(line + n, sizeof line - n, " total=%.1f | thread-game (jalur draw) ms/frame:", busy);
        double hle = 0;
        for (int i = 0; i < HLE_KINDS && n < 760; i++) {
            const double ms = double(cur.hn[i] - win_snap.hn[i]) / 1e6 / 600.0;
            hle += ms;
            n += std::snprintf(line + n, sizeof line - n, " %s=%.1f", hle_name[i], ms);
        }
        std::snprintf(line + n, sizeof line - n, " total=%.1f\n", hle);
        std::fputs(line, stderr);
        static uint64_t last_tested, last_culled;
        const uint64_t tested = offscreen_tested.load(), culled = offscreen_culled.load();
        std::fprintf(stderr, "[luar-layar] per frame: diperiksa=%.0f dilewati=%.0f\n", double(tested - last_tested) / 600.0, double(culled - last_culled) / 600.0);
        last_tested = tested;
        last_culled = culled;
        static uint64_t last_hash[2][4];
        double hash[2][4];
        for (int i = 0; i < 2; i++) {
            const uint64_t total[4] = { tex_hash_count[i].load(), tex_hash_bytes[i].load(), tex_hash_ns[i].load(), tex_hash_changed[i].load() };
            for (int k = 0; k < 4; k++) {
                hash[i][k] = double(total[k] - last_hash[i][k]) / 600.0;
                last_hash[i][k] = total[k];
            }
        }
        std::fprintf(stderr, "[tekstur] hash ulang/frame: %.0f kali %.1f MB %.2f ms berubah=%.2f | di antaranya sudah di-hash di frame sama: %.0f kali %.1f MB %.2f ms berubah=%.2f\n",
                     hash[0][0], hash[0][1] / 1e6, hash[0][2] / 1e6, hash[0][3], hash[1][0], hash[1][1] / 1e6, hash[1][2] / 1e6, hash[1][3]);
        static uint64_t last_tex[5];
        const uint64_t tex[5] = { tex_uploads.load(), tex_upload_bytes.load(), tex_upload_ns.load(), tex_evictions.load(), tex_reloads.load() };
        std::fprintf(stderr, "[tekstur] per 600 frame: unggah=%llu (%.1f MB, %.0f ms) dibuang=%llu dimuat-ulang=%llu\n",
                     (unsigned long long)(tex[0] - last_tex[0]), double(tex[1] - last_tex[1]) / 1e6, double(tex[2] - last_tex[2]) / 1e6,
                     (unsigned long long)(tex[3] - last_tex[3]), (unsigned long long)(tex[4] - last_tex[4]));
        for (int i = 0; i < 5; i++)
            last_tex[i] = tex[i];
        static uint64_t last_delay[2], last_vb[2];
        const uint64_t delay_now[2] = { __atomic_load_n(&hle_delay_ns, __ATOMIC_RELAXED), __atomic_load_n(&hle_delay_calls, __ATOMIC_RELAXED) };
        const uint64_t vb_now[2] = { senran_vblank_wait_ns.load(), senran_vblank_wait_calls.load() };
        std::fprintf(stderr, "[game] tunggu per frame (semua thread game): DelayThread=%.1f ms (%.0f kali) vblank=%.1f ms (%.1f kali)\n",
                     double(delay_now[0] - last_delay[0]) / 1e6 / 600.0, double(delay_now[1] - last_delay[1]) / 600.0,
                     double(vb_now[0] - last_vb[0]) / 1e6 / 600.0, double(vb_now[1] - last_vb[1]) / 600.0);
        for (int i = 0; i < 2; i++) { last_delay[i] = delay_now[i]; last_vb[i] = vb_now[i]; }
        hle_delay_report(600.0);
        {
            static uint64_t last_ngs[4];
            const uint64_t n[4] = { ngs::senran_ngs_wait_ns.load(), ngs::senran_ngs_wait_calls.load(), ngs::senran_ngs_upd_ns.load(), ngs::senran_ngs_upd_calls.load() };
            std::fprintf(stderr, "[ngs] per frame: tunggu-kunci-suara=%.2f ms (%.1f kali) | pembaruan NGS=%.2f ms (%.1f kali)\n",
                         double(n[0] - last_ngs[0]) / 1e6 / 600.0, double(n[1] - last_ngs[1]) / 600.0,
                         double(n[2] - last_ngs[2]) / 1e6 / 600.0, double(n[3] - last_ngs[3]) / 600.0);
            for (int i = 0; i < 4; i++) last_ngs[i] = n[i];
        }
        static uint64_t last_skipped;
        const uint64_t skipped_now = tex_hash_skipped.load();
        std::fprintf(stderr, "[tekstur] hash dilewati/frame (hash_hemat): %.0f\n", double(skipped_now - last_skipped) / 600.0);
        last_skipped = skipped_now;
#if defined(__SWITCH__) || defined(SENRAN_SIM)
        switch_report_threads(static_cast<uint64_t>(sec * 1e9));
#endif
        win_start = now;
        win_snap = cur;
    }
}

}  // namespace senran_perf

#ifdef SENRAN_PORT
#define SENRAN_WAIT(kind) senran_perf::ScopedWait senran_wait_scope_(senran_perf::kind)
#else
#define SENRAN_WAIT(kind) ((void)0)
#endif
