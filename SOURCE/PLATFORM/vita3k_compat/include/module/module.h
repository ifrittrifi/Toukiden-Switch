// module/module.h (compat port Senran) — EXPORT Vita3K → fungsi HLE hlen_<nama>(CPU*) untuk runtime rekompilasi.
// Argumen guest dibaca sesuai tata letak lay_out_args Vita3K (r0–r3, stack, s0.. untuk float).
#pragma once
#include <emuenv/state.h>
#include <kernel/types.h>
#include <mem/ptr.h>
#include <util/log.h>
#include <util/align.h>
#include <tuple>
#include <type_traits>
#include <utility>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "recomp_cpu.h"
namespace module { class vargs; }

namespace compat {
enum class Loc { gpr, stack, fp };
struct ArgL { Loc loc; uint32_t off; };
struct LState { uint32_t gpr = 0, stack = 0, fp = 0; };
template <typename A> struct ArmOf { using T = A; };
template <typename P> struct ArmOf<P *> { using T = Ptr<P>; };
template <typename A> constexpr std::pair<ArgL, LState> add(LState s) {
    if constexpr (std::is_same_v<A, float>) return { { Loc::fp, s.fp }, { s.gpr, s.stack, s.fp + 1 } };
    else {
        uint32_t need = (sizeof(A) + 3) / 4, gi = (s.gpr + need - 1) / need * need;
        if (gi + need > 4) { uint32_t so = (s.stack + alignof(A) - 1) / alignof(A) * alignof(A); return { { Loc::stack, so }, { 4, so + (uint32_t)sizeof(A), s.fp } }; }
        return { { Loc::gpr, gi }, { gi + need, s.stack, s.fp } };
    }
}
template <typename... A> constexpr auto layout() {
    std::array<ArgL, sizeof...(A) + 1> out{}; LState s{}; size_t i = 0;
    ((void)([&] { auto r = add<typename ArmOf<A>::T>(s); out[i++] = r.first; s = r.second; }()), ...);
    return out;
}
template <typename A> A rd(CPU *c, ArgL l) {
    using T = typename ArmOf<A>::T;
    T v{};
    if (l.loc == Loc::fp) { if constexpr (std::is_same_v<T, float>) std::memcpy(&v, &c->s[l.off], 4); }
    else if (l.loc == Loc::gpr) {
        if constexpr (sizeof(T) <= 4) { uint32_t x = c->r[l.off]; std::memcpy(&v, &x, sizeof(T)); }
        else { uint64_t x = c->r[l.off] | ((uint64_t)c->r[l.off + 1] << 32); std::memcpy(&v, &x, 8); }
    } else std::memcpy(&v, MEM + c->r[13] + l.off, sizeof(T));
    if constexpr (std::is_pointer_v<A>) return reinterpret_cast<A>(v.address() ? MEM + v.address() : nullptr);
    else return v;
}
template <typename R> void put(CPU *c, const R &r) {
    if constexpr (std::is_same_v<R, float>) std::memcpy(&c->s[0], &r, 4);
    else if constexpr (requires { r.address(); }) c->r[0] = r.address();
    else if constexpr (sizeof(R) == 8) { uint64_t x; std::memcpy(&x, &r, 8); c->r[0] = (uint32_t)x; c->r[1] = (uint32_t)(x >> 32); }
    else c->r[0] = (uint32_t)r;
}
SceUID current_thread_id();
template <auto Fn, typename R, typename... A> void bridge(CPU *c, const char *name, R (*)(EmuEnvState &, SceUID, const char *, A...)) {
    static constexpr auto L = layout<A...>();
    static const bool trace = std::getenv("SENRAN_TRACE_GXM") != nullptr;
    static const char *const dw = std::getenv("SENRAN_DUMP_WORDS");   // sekali saja: dipanggil di tiap panggilan HLE
    if (dw && trace) {   // debug: SENRAN_DUMP_WORDS=alamat_hex
        uint32_t a = (uint32_t)std::strtoul(dw, nullptr, 16); uint32_t w[4]; std::memcpy(w, MEM + a, 16);
        std::fprintf(stderr, "[dump] %08X: %08X %08X %08X %08X\n", a, w[0], w[1], w[2], w[3]);
    }
    if (trace) std::fprintf(stderr, "[hle] %s(r0=%08X r1=%08X r2=%08X r3=%08X) lr=%08X\n", name, c->r[0], c->r[1], c->r[2], c->r[3], c->r[14]);
    [&]<size_t... I>(std::index_sequence<I...>) {
        if constexpr (std::is_void_v<R>) Fn(g_emuenv(), current_thread_id(), name, rd<A>(c, L[I])...);
        else put(c, Fn(g_emuenv(), current_thread_id(), name, rd<A>(c, L[I])...));
    }(std::index_sequence_for<A...>{});
}
} // namespace compat

#define UNIMPLEMENTED() ([&]() { LOG_WARN_ONCE("Unimplemented {} import called.", export_name); return 0; })()
#define STUBBED(info) ([&]() { LOG_WARN_ONCE("Stubbed {} import called. ({})", export_name, info); return 0; })()
#define CALL_EXPORT(name, ...) export_##name(emuenv, thread_id, #name, ##__VA_ARGS__)
#define DECL_EXPORT(ret, name, ...) ret export_##name(EmuEnvState &emuenv, SceUID thread_id, const char *export_name, ##__VA_ARGS__)
#define EXPORT(ret, name, ...) \
    DECL_EXPORT(ret, name, ##__VA_ARGS__); \
    extern "C" void hlen_##name(CPU *c) { compat::bridge<&export_##name>(c, #name, &export_##name); } \
    DECL_EXPORT(ret, name, ##__VA_ARGS__)
#define LIBRARY_INIT(name) static void export_library_init_##name(EmuEnvState &emuenv)
#define VAR_EXPORT(name) Address export_##name(EmuEnvState &emuenv)
