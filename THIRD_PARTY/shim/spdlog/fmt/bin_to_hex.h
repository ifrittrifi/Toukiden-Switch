// shim spdlog::to_hex (port Senran)
#pragma once
#include <fmt/format.h>
#include <string>
namespace spdlog {
template <typename C> std::string to_hex(const C &c, size_t per_line = 32) {
    std::string s; size_t i = 0;
    for (auto b : c) { s += fmt::format("{:02x}", static_cast<unsigned>(static_cast<unsigned char>(b))); if (++i % per_line == 0) s += '\n'; else s += ' '; }
    return s;
}
}
