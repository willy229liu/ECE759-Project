#pragma once

#include "fog/renderer.hpp"
#include <ostream>
#include <stdexcept>

namespace fog::cli {

inline int integer(const std::string& value) {
    std::size_t end;
    const int result = std::stoi(value, &end);
    if (end != value.size()) throw std::invalid_argument("Invalid integer: " + value);
    return result;
}

inline bool parse_backend_option(BackendOptions& options, const std::string& key, const std::string& value) {
    if (key == "--density-access") {
        if (value == "global") options.density_access = DensityAccess::global;
        else if (value == "texture") options.density_access = DensityAccess::texture;
        else throw std::invalid_argument("Density access must be global or texture.");
        return true;
    }
    if (key == "--density-format") {
        if (value == "f32") options.density_format = DensityFormat::f32;
        else if (value == "u8") options.density_format = DensityFormat::u8;
        else throw std::invalid_argument("Density format must be f32 or u8.");
        return true;
    }
    int* setting;
    if (key == "--threads") setting = &options.threads;
    else if (key == "--block-x") setting = &options.block_x;
    else if (key == "--block-y") setting = &options.block_y;
    else return false;
    const int count = integer(value);
    if (count < 1) throw std::invalid_argument(key + " must be a positive integer.");
    *setting = count;
    return true;
}

inline const char* density_access_name(DensityAccess access) {
    return access == DensityAccess::texture ? "texture" : "global";
}

inline const char* density_format_name(DensityFormat format) {
    return format == DensityFormat::u8 ? "u8" : "f32";
}

inline void print_backend_help(std::ostream& out) {
    out << "  --backend cpu|openmp|cuda     Select a renderer (default cpu)\n"
        << "  --threads N                  OpenMP thread request (default runtime setting)\n"
        << "  --block-x N --block-y N       CUDA block dimensions (default 16 x 16)\n"
        << "  --density-access global|texture  CUDA sampling source (default global)\n"
        << "  --density-format f32|u8      CUDA density storage, u8 = 8-bit (default f32)\n"
        << "  --list-backends              Show backend availability\n";
}

inline void list_backends(std::ostream& out) {
    for (const auto& backend : renderer_backends()) {
        out << backend.name << ": " << backend.description;
        if (backend.unavailable_reason.empty()) out << " [available]";
        else out << " [unavailable: " << backend.unavailable_reason << ']';
        out << '\n';
    }
}

inline void write_device_timings(std::ostream& out, const RenderStats& stats) {
    if (stats.kernel_ms) out << ", \"kernel_ms\": " << *stats.kernel_ms;
    if (stats.upload_ms) out << ", \"upload_ms\": " << *stats.upload_ms;
    if (stats.download_ms) out << ", \"download_ms\": " << *stats.download_ms;
    if (stats.convert_ms) out << ", \"convert_ms\": " << *stats.convert_ms;
}

} // namespace fog::cli
