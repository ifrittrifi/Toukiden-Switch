// io/functions.h (compat) — SceAvPlayer hanya butuh expand_path: jalur guest ("app0:...") → jalur host.
#pragma once
#include <io/state.h>
#include <util/fs.h>
extern "C" void hle_map_path(const char *g, char *out, size_t cap);
inline fs::path expand_path(IOState &, const char *path, const fs::path &) {
    char out[1024];
    hle_map_path(path, out, sizeof out);
    return fs::path(out);
}
