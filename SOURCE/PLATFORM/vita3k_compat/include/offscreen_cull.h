// offscreen_cull.h — lewati draw yang seluruhnya di luar layar sebelum masuk ke renderer.
//
// Game mengirim ~40% draw kota yang tidak menyentuh layar (terukur di simulasi). Di Vita biayanya kecil; di sini tiap draw
// memakan salinan data, descriptor, dan waktu GPU. GPU memotong semuanya di bidang klip, jadi melewatinya tidak mengubah gambar.
//
// Hanya untuk vertex shader yang posisinya terbukti = matriks (4 vec4 pertama uniform buffer 0) x vtxPos. Tiap shader diperiksa
// dengan 3.000 masukan acak atas hasil terjemahannya (sim/README.md). Shader lain, termasuk tokoh bertulang, tidak disentuh.
#pragma once

#include <gxm/types.h>
#include <senran_perf.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

extern "C" int switch_config(const char *key);

namespace offscreen_cull {

struct Shader {
    uint64_t hash; // 8 byte pertama hash program vertex
    uint16_t reg; // register pa (satuan vec4) tempat vtxPos
};
constexpr Shader shaders[] = {
    { 0x04b6215acfdbc790ull, 3 },
    { 0x335c25951fa9ac38ull, 3 },
    { 0x3942d6c4bfde30f7ull, 3 },
    { 0x4dae73bfe0169426ull, 3 },
    { 0x57622919bc98fb78ull, 3 },
    { 0x73a5efed895484dfull, 3 },
    { 0x7caa384c5498ce83ull, 3 },
    { 0x952c160ab06aded5ull, 4 },
    { 0x96fde8a5c8b7fec6ull, 2 },
    { 0xa301474655d2b659ull, 4 },
    { 0xa7258275dfca504bull, 3 },
    { 0xb050e902b4c0aa65ull, 1 },
    { 0xb344c1f80007a8f3ull, 1 },
    { 0xd9c32a4342fc0c4aull, 1 },
    { 0xdd1d96e9cd13e1f8ull, 3 },
};

struct Box {
    float lo[3], hi[3];
    bool valid;
};

// batas posisi semua vertex dari indeks terkecil sampai terbesar yang dipakai draw
inline Box bounds(const uint8_t *data, uint32_t stride, const void *indices, uint32_t count, bool wide, int32_t base_vertex) {
    uint32_t first = UINT32_MAX, last = 0;
    if (wide) {
        const uint32_t *d = static_cast<const uint32_t *>(indices);
        for (uint32_t i = 0; i < count; i++) {
            first = d[i] < first ? d[i] : first;
            last = d[i] > last ? d[i] : last;
        }
    } else {
        const uint16_t *d = static_cast<const uint16_t *>(indices);
        uint16_t a = UINT16_MAX, b = 0;
        for (uint32_t i = 0; i < count; i++) {
            a = d[i] < a ? d[i] : a;
            b = d[i] > b ? d[i] : b;
        }
        first = a;
        last = b;
    }
    Box box{ { INFINITY, INFINITY, INFINITY }, { -INFINITY, -INFINITY, -INFINITY }, true };
    const uint8_t *p = data + (uint64_t(first) + uint32_t(base_vertex)) * stride;
    float sum = 0.0f;
    for (uint32_t i = first; i <= last; i++, p += stride) {
        float v[3];
        std::memcpy(v, p, sizeof v);
        for (int k = 0; k < 3; k++) {
            box.lo[k] = v[k] < box.lo[k] ? v[k] : box.lo[k];
            box.hi[k] = v[k] > box.hi[k] ? v[k] : box.hi[k];
            sum += v[k] * 0.0f; // NaN atau tak hingga membuat sum menjadi NaN
        }
    }
    box.valid = sum == 0.0f;
    return box;
}

// benar hanya bila kedelapan sudut kotak berada di luar bidang klip yang sama
inline bool outside(const Box &box, const float *m) {
    if (!box.valid)
        return false;
    unsigned all = 0x1F;
    for (int corner = 0; corner < 8; corner++) {
        const float x = corner & 1 ? box.hi[0] : box.lo[0];
        const float y = corner & 2 ? box.hi[1] : box.lo[1];
        const float z = corner & 4 ? box.hi[2] : box.lo[2];
        const float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
        const float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
        const float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
        // kelonggaran pembulatan: jumlah besar tiap suku x 1e-5
        const float slack = 1e-5f * (std::fabs(m[0] * x) + std::fabs(m[4] * y) + std::fabs(m[8] * z) + std::fabs(m[12])
                                + std::fabs(m[1] * x) + std::fabs(m[5] * y) + std::fabs(m[9] * z) + std::fabs(m[13])
                                + std::fabs(m[3] * x) + std::fabs(m[7] * y) + std::fabs(m[11] * z) + std::fabs(m[15]));
        unsigned out = 0;
        out |= cx > cw + slack ? 1u : 0u;
        out |= cx < -cw - slack ? 2u : 0u;
        out |= cy > cw + slack ? 4u : 0u;
        out |= cy < -cw - slack ? 8u : 0u;
        out |= cw < -slack ? 16u : 0u;
        all &= out;
        if (!all)
            return false;
    }
    return true;
}

// Kotak tersimpan hanya boleh memutuskan "terlihat". Keputusan "di luar layar" selalu dihitung ulang dari data saat ini,
// jadi memori yang isinya berganti tidak bisa menghilangkan benda.
struct Entry {
    const void *data, *indices;
    uint32_t count, stride;
    Box box;
};
inline Entry cache[4096]; // hanya dipakai thread yang memanggil sceGxmDraw

inline bool skip(uint64_t hash, const SceGxmVertexProgram &program, const uint8_t *const *streams, const float *matrix, const void *indices,
    uint32_t count, bool wide, int32_t base_vertex) {
    const Shader *shader = nullptr;
    for (const Shader &s : shaders)
        if (s.hash == hash)
            shader = &s;
    if (!shader || !count || !matrix)
        return false;
    for (const SceGxmVertexAttribute &a : program.attributes) {
        if (a.regIndex != shader->reg * 4)
            continue;
        const SceGxmVertexStream &stream = program.streams[a.streamIndex];
        if (a.format != SCE_GXM_ATTRIBUTE_FORMAT_F32 || a.componentCount < 3 || stream.stride < 12 || !streams[a.streamIndex]
            || (stream.indexSource != SCE_GXM_INDEX_SOURCE_EACH_VERTEX_16BIT && stream.indexSource != SCE_GXM_INDEX_SOURCE_EACH_VERTEX_32BIT))
            return false;
        const uint8_t *data = streams[a.streamIndex] + a.offset;
        senran_perf::offscreen_tested.fetch_add(1, std::memory_order_relaxed);
        const uintptr_t mix = (reinterpret_cast<uintptr_t>(indices) >> 1) * 0x9E3779B1u ^ (reinterpret_cast<uintptr_t>(data) >> 2) * 0x85EBCA77u;
        Entry &e = cache[(mix >> 7) % 4096];
        const bool known = e.data == data && e.indices == indices && e.count == count && e.stride == stream.stride;
        if (known && !outside(e.box, matrix))
            return false;
        e = { data, indices, count, stream.stride, bounds(data, stream.stride, indices, count, wide, base_vertex) };
        if (!outside(e.box, matrix))
            return false;
        senran_perf::offscreen_culled.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    return false;
}

} // namespace offscreen_cull
