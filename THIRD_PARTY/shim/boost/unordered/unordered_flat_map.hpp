// shim boost unordered → std (port Senran: tanpa boost). Hasher mendukung std::array/pair/tuple seperti boost::hash.
#pragma once
#include <unordered_map>
#include <unordered_set>
#include <array>
#include <tuple>
#include <utility>
#include <functional>
namespace senran_detail {
inline void hash_mix(size_t &seed, size_t v) { seed ^= v + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2); }
template <typename T> struct hasher {
    size_t operator()(const T &v) const {
        if constexpr (requires { std::hash<T>{}(v); }) return std::hash<T>{}(v);
        else if constexpr (requires { std::tuple_size<T>::value; }) {
            size_t s = 0; std::apply([&](const auto &...e) { (hash_mix(s, hasher<std::decay_t<decltype(e)>>{}(e)), ...); }, v); return s;
        } else { size_t s = 0; for (const auto &e : v) hash_mix(s, hasher<std::decay_t<decltype(e)>>{}(e)); return s; }
    }
};
}
namespace boost { namespace unordered {
template <typename K, typename V, typename H = senran_detail::hasher<K>, typename E = std::equal_to<K>> using unordered_flat_map = std::unordered_map<K, V, H, E>;
template <typename K, typename H = senran_detail::hasher<K>, typename E = std::equal_to<K>> using unordered_flat_set = std::unordered_set<K, H, E>;
template <typename K, typename V, typename H = senran_detail::hasher<K>, typename E = std::equal_to<K>> using unordered_node_map = std::unordered_map<K, V, H, E>;
} }
