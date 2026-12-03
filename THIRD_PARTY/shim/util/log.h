// shim/util/log.h — pengganti logger Vita3K (spdlog) untuk port: cetak ke stderr via fmt.
#pragma once
#include <fmt/format.h>
#include <cstdio>
#include <util/fs.h>
#include <string>
#include <utility>
#include <type_traits>
template <typename S, typename... A> inline std::string senran_fmt(const S &f, A &&...a) {
    if constexpr (std::is_same_v<std::decay_t<S>, fmt::runtime_format_string<char>>) return fmt::format(f, std::forward<A>(a)...);
    else return fmt::format(fmt::runtime(f), std::forward<A>(a)...);
}
#ifndef SENRAN_SHADER_LOG_LEVEL
#define SENRAN_SHADER_LOG_LEVEL 2   /* 0=trace 1=debug 2=info 3=warn 4=error */
#endif
#define SENRAN_LOG_(lvl, tag, ...) do { if ((lvl) >= SENRAN_SHADER_LOG_LEVEL) fmt::print(stderr, "[shader:" tag "] {}\n", senran_fmt(__VA_ARGS__)); } while (0)
#define LOG_TRACE(...) SENRAN_LOG_(0, "trace", __VA_ARGS__)
#define LOG_DEBUG(...) SENRAN_LOG_(1, "debug", __VA_ARGS__)
#define LOG_INFO(...) SENRAN_LOG_(2, "info", __VA_ARGS__)
#define LOG_WARN(...) SENRAN_LOG_(3, "warn", __VA_ARGS__)
#define LOG_ERROR(...) SENRAN_LOG_(4, "error", __VA_ARGS__)
#define LOG_CRITICAL(...) SENRAN_LOG_(5, "critical", __VA_ARGS__)
#define LOG_INFO_ONCE(...) do { static bool _once = false; if (!_once) { _once = true; LOG_INFO(__VA_ARGS__); } } while (0)
#define LOG_RAW(...) fmt::print(stderr, __VA_ARGS__)
#define LOG_DISASM(...) do { if (senran_log_disasm) fmt::print(stderr, "{}\n", senran_fmt(__VA_ARGS__)); } while (0)
#define LOG_SHADER_CODE(...) do { } while (0)
inline bool senran_log_disasm = false;
template <typename T> inline std::string log_hex(T v) { return fmt::format("0x{:0X}", v); }
#define LOG_TRACE_ONCE(...) do { static bool _once = false; if (!_once) { _once = true; LOG_TRACE(__VA_ARGS__); } } while (0)
#define LOG_DEBUG_ONCE(...) do { static bool _once = false; if (!_once) { _once = true; LOG_DEBUG(__VA_ARGS__); } } while (0)
#define LOG_WARN_ONCE(...) do { static bool _once = false; if (!_once) { _once = true; LOG_WARN(__VA_ARGS__); } } while (0)
#define LOG_ERROR_ONCE(...) do { static bool _once = false; if (!_once) { _once = true; LOG_ERROR(__VA_ARGS__); } } while (0)
#define LOG_CRITICAL_ONCE(...) do { static bool _once = false; if (!_once) { _once = true; LOG_CRITICAL(__VA_ARGS__); } } while (0)
#define LOG_ERROR_IF(c, ...) do { if (c) LOG_ERROR(__VA_ARGS__); } while (0)
#define LOG_WARN_IF(c, ...) do { if (c) LOG_WARN(__VA_ARGS__); } while (0)
#define RET_ERROR(error) ([&]() { LOG_ERROR_ONCE("{} returned {} ({})", export_name, #error, log_hex(error)); return static_cast<int>(error); })()
#include <type_traits>
// formatter enum → nilai integer (Vita3K memakai boost::describe untuk nama enum)
template <typename E> requires std::is_enum_v<E>
struct fmt::formatter<E> : fmt::formatter<std::underlying_type_t<E>> {
    auto format(E e, fmt::format_context &ctx) const { return fmt::formatter<std::underlying_type_t<E>>::format(static_cast<std::underlying_type_t<E>>(e), ctx); }
};
#define LOG_CRITICAL_IF(c, ...) do { if (c) LOG_CRITICAL(__VA_ARGS__); } while (0)
#define LOG_DEBUG_IF(c, ...) do { if (c) LOG_DEBUG(__VA_ARGS__); } while (0)
#define LOG_INFO_IF(c, ...) do { if (c) LOG_INFO(__VA_ARGS__); } while (0)
#define LOG_TRACE_IF(c, ...) do { if (c) LOG_TRACE(__VA_ARGS__); } while (0)
