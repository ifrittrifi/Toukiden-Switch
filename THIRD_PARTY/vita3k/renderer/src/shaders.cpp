// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <string_view>
#include <renderer/shaders.h>

#include <renderer/vulkan/state.h>

#include <gxm/types.h>
#include <renderer/state.h>
#include <renderer/types.h>
#include <shader/spirv_recompiler.h>
#include <shader/usse_utilities.h>
#include <util/fs.h>
#include <util/log.h>

#include <string>
#include <vector>

namespace renderer {

bool get_shaders_cache_hashs(State &renderer) {
    const std::string hash_file_name = fmt::format("hashs-{}.dat", (renderer.current_backend == Backend::OpenGL) ? "gl" : "vk");

    std::ifstream shaders_hashs(renderer.shaders_path / hash_file_name, std::ios::in | std::ios::binary);
    if (!shaders_hashs.is_open())
        return false;

    renderer.shaders_cache_hashs.clear();
    // Read size of hashes list
    size_t size;
    shaders_hashs.read(reinterpret_cast<char *>(&size), sizeof(size));

    // daftar yang terpotong atau rusak diabaikan (jumlah acak bisa membuat game macet saat dibuka)
    if (!shaders_hashs || size > 100000)
        return false;

    // Check version of cache
    uint32_t versionInFile;
    shaders_hashs.read(reinterpret_cast<char *>(&versionInFile), sizeof(uint32_t));
    uint32_t features_mask;
    shaders_hashs.read(reinterpret_cast<char *>(&features_mask), sizeof(uint32_t));
    if (versionInFile != shader::CURRENT_VERSION || features_mask != renderer.get_features_mask()) {
        shaders_hashs.close();
        fs::remove_all(renderer.shaders_path);
        fs::remove_all(renderer.shaders_log_path);
        if (versionInFile != shader::CURRENT_VERSION)
            LOG_WARN("Current version of cache: {}, is outdated, recreate it.", versionInFile);
        else
            LOG_WARN("Incompatible GPU features enabled, recreating shader cache");
        return false;
    }

    if (renderer.current_backend == Backend::Vulkan) {
        // Read the pipeline cache
        dynamic_cast<vulkan::VKState &>(renderer).pipeline_cache.read_pipeline_cache();
    }

    // Read Hashs info value
    for (size_t a = 0; a < size; a++) {
        auto read = [&shaders_hashs]() {
            Sha256Hash hash;

            shaders_hashs.read(reinterpret_cast<char *>(hash.data()), sizeof(Sha256Hash));

            return hash;
        };

        ShadersHash hash;
        hash.frag = read();
        hash.vert = read();

        renderer.shaders_cache_hashs.push_back({ hash.frag, hash.vert });
    }

    shaders_hashs.close();

    return !renderer.shaders_cache_hashs.empty();
}

void save_shaders_cache_hashs(State &renderer, std::vector<ShadersHash> &shaders_cache_hashs) {
    fs::create_directories(renderer.shaders_path);
    std::string hash_file_name = fmt::format("hashs-{}.dat", (renderer.current_backend == Backend::OpenGL) ? "gl" : "vk");
    std::ofstream shaders_hashs(renderer.shaders_path / hash_file_name, std::ios::out | std::ios::binary);

    if (shaders_hashs.is_open()) {
        // Write Size of shaders cache hashes list
        const auto size = shaders_cache_hashs.size();
        shaders_hashs.write(reinterpret_cast<const char *>(&size), sizeof(size));

        // Write version of cache
        const uint32_t versionInFile = shader::CURRENT_VERSION;
        shaders_hashs.write(reinterpret_cast<const char *>(&versionInFile), sizeof(uint32_t));
        const uint32_t features_mask = renderer.get_features_mask();
        shaders_hashs.write(reinterpret_cast<const char *>(&features_mask), sizeof(uint32_t));

        // Write shader hash list
        for (const auto &hash : shaders_cache_hashs) {
            auto write = [&shaders_hashs](const Sha256Hash &hash) {
                shaders_hashs.write(reinterpret_cast<const char *>(hash.data()), sizeof(Sha256Hash));
            };

            write(hash.frag);
            write(hash.vert);
        }
        shaders_hashs.close();
    }
}

static bool load_shader(const fs::path &shader_name, char **destination, std::size_t &size_read) {
    std::ifstream is(shader_name, std::ifstream::binary);
    if (!is) {
        return false;
    }

    is.seekg(0, std::ifstream::end);
    size_read = is.tellg();
    is.seekg(0);

    if (size_read == 0) {
        return false;
    }

    if (destination == nullptr) {
        return true;
    }

    is.read(*destination, size_read);
    return true;
}

// Shader bertulang yang terbukti (20.000 masukan acak per shader, termasuk indeks di luar batas) hanya membaca baris rata 16 byte.
static bool rows_proven(std::string_view hash_or_file) {
    static constexpr std::string_view proven[] = {
        "455ed56738b15059b22ec2204b62d4b78a5443e762f76c77cdbadbd91177368b",
        "58e0ff3001750c98a961df4d3b2e1bd7ce98b2f01ba9d418cea9d00e14ed2d01",
        "0260dd84da322d3c11f92169ae452d05026d82ffc98685b328c01f09cbf929f4",
        "3f0f9e1c477de1e70337789fb96abb51d68a0edbd7bbd22db03a71d876e0fa6b",
        "4621e88281eaaae74826d084d2c4ca3cb41fc079ead4e6b3ee88ddfb2547eeaa",
        "260df0a3827ecd3f77ec21630c443d449e7f9e6786403bcd61394745862e4ee9",
        "7dc8465a91db01a220c42c4a12fb344eb0bded1f51ec17a34adbf9aef776bc7b",
        "9d5400fb20d10eaa8680ff0f46df46a775c96383ba1e50a8f6b6a75e81cb4e8c",
        "2cd3c4a751d8cf9f4caa7e3e6969bff76826811436dfa8d4796ccd9df2a93560",
        "3f0b54684db61f61f1710c6e47c1324b44003025c611d94f7bc556b1d50ffe07",
        "241883a0b98bfe9aa8da115d6d46b58cd6e28bcbefdd8b15fc677e99718fcd27",
        "7f5d1c7c66b3e72ef556021939f3b296a3fa7a69b84c74d6d3966a907e5211f4",
    };
    for (const std::string_view hash : proven)
        if (hash_or_file.find(hash) != std::string_view::npos)
            return true;
    return false;
}

// berkas cache bisa terpotong (game ditutup saat menulis): hanya terima SPIR-V yang berawalan benar
static void drop_invalid_spirv(std::vector<uint32_t> &source, const std::string &name) {
    if (source.size() < 5 || source[0] != 0x07230203u)
        source.clear();
    // Port: shader lama yang membaca buffer per kata dibuat ulang (penerjemah baru menamai fungsinya fetchMemoryWord/fetchMemoryRow).
    // Hanya shader itu yang terkena; versi cache tidak dinaikkan supaya shader lain tidak ikut dibuat ulang.
    static constexpr std::string_view old_fetch("fetchMemory\0", 12);
    if (!source.empty() && std::string_view(reinterpret_cast<const char *>(source.data()), source.size() * 4).find(old_fetch) != std::string_view::npos)
        source.clear();
    // terbitan 15e0b09/29e3af0 menyertakan jalur cadangan di shader ini: benar, tetapi kompilasi pipelinenya berat
    static constexpr std::string_view with_fallback("fetchMemoryWord\0", 16);
    if (!source.empty() && rows_proven(name) && std::string_view(reinterpret_cast<const char *>(source.data()), source.size() * 4).find(with_fallback) != std::string_view::npos)
        source.clear();
}

static Sha256Hash get_shader_hash(const SceGxmProgram &program) {
    const Sha256Hash hash_bytes = sha256(&program, program.size);
    return hash_bytes;
}

template <typename R>
static R load_shader_generic(const fs::path &shader_path) {
    std::size_t read_size = 0;
    R source;

    if (load_shader(shader_path, nullptr, read_size)) {
        source.resize((read_size + sizeof(typename R::value_type) - 1) / sizeof(typename R::value_type));

        char *dest_pointer = reinterpret_cast<char *>(source.data());
        load_shader(shader_path, &dest_pointer, read_size);
    }

    return source;
}

static shader::GeneratedShader load_shader_generic(shader::Target target, const SceGxmProgram &program, const FeatureState &features, const shader::Hints &hints, bool maskupdate, const fs::path &shader_cache_path, const fs::path &shaderlog_path, const char *shader_type_str, const std::string &shader_version, bool shader_cache) {
    // TODO: no need to recompute the hash here
    const std::string hash_text = hex_string(get_shader_hash(program));
    // Set Shader Hash with Version
    const std::string hash_hex_ver = fmt::format("{}-{}", shader_version, hash_text);
    const auto get_shader_path = [&](const char *ext) {
        return shader_cache_path / fmt::format("{}.{}", hash_hex_ver, ext);
    };
    const auto get_shaderlog_path = [&](const char *ext) {
        return shaderlog_path / fmt::format("{}.{}", hash_hex_ver, ext);
    };

    const auto shader_path = get_shader_path(shader_type_str);
    // port: untuk Vulkan berkas .spv di disk SELALU dicoba dibaca. Semula hanya bila hash shader tercatat di indeks
    // (hashs-vk.dat), padahal indeks itu jarang sempat tersimpan sehingga shader yang sudah ada di disk dibuat ulang tiap sesi.
    // Nama berkas memuat versi penerjemah dan hash program, jadi berkas lama yang tidak cocok tidak pernah terpakai.
    if (shader_cache || target != shader::Target::GLSLOpenGL) {
        if (target == shader::Target::GLSLOpenGL) {
            std::string source = load_shader_generic<std::string>(shader_path);
            if (!source.empty()) {
                return { source, std::vector<uint32_t>() };
            }
        } else {
            std::vector<uint32_t> source = load_shader_generic<std::vector<uint32_t>>(get_shader_path("spv"));
            drop_invalid_spirv(source, hash_text);
            if (!source.empty())
                return { "", source };
        }
    }

    LOG_INFO("Generating {} shader {}", shader_type_str, hash_text);

    auto shader_log_path = get_shaderlog_path("gxp");
#if defined(SENRAN_PORT) && defined(__SWITCH__)
    constexpr bool write_shader_logs = false;   // gxp dan disassembly tidak ditulis di perangkat
#else
    constexpr bool write_shader_logs = true;
#endif
    if (write_shader_logs) {
        fs::create_directories(shaderlog_path);
        // Dump gxp binary
        fs_utils::dump_data(shader_log_path, &program, program.size);
    }
    const auto write_data_with_ext = [&](const std::string &ext, const std::string &data) {
        fs::path out_path;
        // Vulkan hanya membaca .spv: teks disassembly (vert.spv.txt) tidak perlu ditulis ke SD
        if (!write_shader_logs && target != shader::Target::GLSLOpenGL)
            return true;
        if (ext == shader_type_str) {
            out_path = shader_path;
        } else if (!write_shader_logs) {
            return true;
        } else {
            out_path = shader_log_path;
            out_path.replace_extension(ext);
        }
        fs_utils::dump_data(out_path, data.c_str(), data.size());
        return true;
    };

    fs::create_directories(shader_cache_path);

    shader::usse::utils::fetch_rows_proven = rows_proven(hash_text);
    shader::GeneratedShader source = shader::convert_gxp(program, hash_text, features, target, hints, maskupdate, false, write_data_with_ext);

    // Copy shader generate to shaders cache
    const auto shaders_cache_path = fs::path(shader_cache_path);
    fs::create_directories(shaders_cache_path);

    if (target != shader::Target::GLSLOpenGL) {
        const auto shader_dst_path = get_shader_path("spv");
        // tulis ke berkas sementara lalu ganti nama, supaya cache tidak pernah setengah jadi
        fs::path tmp_path = shader_dst_path;
        tmp_path += ".tmp";
        if (fs_utils::dump_data(tmp_path, source.spirv.data(), sizeof(uint32_t) * source.spirv.size())) {
            std::remove(shader_dst_path.string().c_str());
            std::rename(tmp_path.string().c_str(), shader_dst_path.string().c_str());
        }
    }

    return source;
}

std::string load_glsl_shader(const SceGxmProgram &program, const FeatureState &features, const shader::Hints &hints, bool maskupdate, const fs::path &shader_cache_path, const fs::path &shader_log_path, const std::string &shader_version, bool shader_cache) {
    SceGxmProgramType program_type = program.get_type();

    auto shader_type_to_str = [](SceGxmProgramType type) {
        return (type == SceGxmProgramType::Vertex) ? "vert" : ((type == SceGxmProgramType::Fragment) ? "frag" : "unknown");
    };

    const char *shader_type_str = shader_type_to_str(program_type);

    return load_shader_generic(shader::Target::GLSLOpenGL, program, features, hints, maskupdate, shader_cache_path, shader_log_path, shader_type_str, shader_version, shader_cache).glsl;
}

std::vector<uint32_t> load_spirv_shader(const SceGxmProgram &program, const FeatureState &features, bool is_vulkan, const shader::Hints &hints, bool maskupdate, const fs::path &shader_cache_path, const fs::path &shader_log_path, const std::string &shader_version, bool shader_cache) {
    const shader::Target target = is_vulkan ? shader::Target::SpirVVulkan : shader::Target::SpirVOpenGL;
    auto shader_type_to_str = [](SceGxmProgramType type) {
        return (type == SceGxmProgramType::Vertex) ? "vert.spv.txt" : ((type == SceGxmProgramType::Fragment) ? "frag.spv.txt" : "unknown.spv.txt");
    };
    const char *shader_type_str = shader_type_to_str(program.get_type());

    return load_shader_generic(target, program, features, hints, maskupdate, shader_cache_path, shader_log_path, shader_type_str, shader_version, shader_cache).spirv;
}

std::string pre_load_shader_glsl(const fs::path &shader_path) {
    return load_shader_generic<std::string>(shader_path);
}

std::vector<uint32_t> pre_load_shader_spirv(const fs::path &shader_path) {
    std::vector<uint32_t> source = load_shader_generic<std::vector<uint32_t>>(shader_path);
    drop_invalid_spirv(source, shader_path.string());
    return source;
}

} // namespace renderer
