// emuenv/state.h (compat port Senran) — subset EmuEnvState yang dipakai modul SceGxm + renderer Vita3K.
#pragma once
#include <config/config.h>
#include <config/state.h>
#include <display/state.h>
#include <gxm/state.h>
#include <kernel/state.h>
#include <io/state.h>
#include <mem/state.h>
#include <ngs/state.h>
#include <renderer/state.h>
#include <util/fs.h>
#include <memory>
#include <string>

struct EmuEnvState {
    MemState &mem;
    Config &cfg;
    GxmState &gxm;
    KernelState &kernel;
    DisplayState &display;
    IOState &io;
    ngs::State ngs;
    fs::path vita_fs_path; // hanya diteruskan SceAvPlayer ke expand_path (tidak dipakai versi port)
    std::unique_ptr<renderer::State> renderer;
    fs::path cache_path, static_assets_path, shared_path, log_path;
    std::string self_name;
    EmuEnvState(MemState &m, Config &c, GxmState &g, KernelState &k, DisplayState &d, IOState &i)
        : mem(m), cfg(c), gxm(g), kernel(k), display(d), io(i) {}
};
EmuEnvState &g_emuenv();
