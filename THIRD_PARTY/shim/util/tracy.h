#pragma once
#define TRACY_FUNC(...)
#define TRACY_FUNC_N(...)
#define TRACY_FUNC_COMMONS(...)
#define TRACY_FUNC_COMMANDS(...)
#define TRACY_FUNC_COMMANDS_SET_STATE(...)
#define TRACY_MODULE_NAME(...)
#define TRACY_MODULE_NAME_N(...)
#include <sstream>
#include <string>
struct MemState;
template <typename T> std::string to_debug_str(const MemState &, T type) { std::ostringstream s; s << type; return s.str(); }
