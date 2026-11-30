#include "render_backends.hpp"
#include <stdexcept>

namespace fog {
namespace {

std::unique_ptr<Renderer> cpu_factory(const BackendOptions&) {
    return detail::make_cpu_renderer();
}

using Factory = std::unique_ptr<Renderer>(*)(const BackendOptions&);
struct Backend {
    const char* name;
    const char* description;
    Factory create;
    std::string (*check)();
    const char* build_option;
};

const Backend backends[] = {
    {"cpu", "single-threaded C++ reference renderer", cpu_factory, nullptr, ""},
#ifdef FOG_ENABLE_OPENMP
    {"openmp", "OpenMP CPU renderer", detail::make_openmp_renderer, detail::openmp_unavailable_reason, ""},
#else
    {"openmp", "OpenMP CPU renderer", nullptr, nullptr, "FOG_ENABLE_OPENMP"},
#endif
#ifdef FOG_ENABLE_CUDA
    {"cuda", "NVIDIA CUDA renderer", detail::make_cuda_renderer, detail::cuda_unavailable_reason, ""},
#else
    {"cuda", "NVIDIA CUDA renderer", nullptr, nullptr, "FOG_ENABLE_CUDA"},
#endif
};

std::string unavailable_reason(const Backend& backend) {
    if (!backend.create) return std::string("build with -D") + backend.build_option + "=ON";
    return backend.check ? backend.check() : "";
}

} // namespace

std::vector<BackendInfo> renderer_backends() {
    std::vector<BackendInfo> result;
    for (const auto& backend : backends)
        result.push_back({backend.name, backend.description, unavailable_reason(backend)});
    return result;
}

std::unique_ptr<Renderer> make_renderer(const std::string& name, const BackendOptions& options) {
    if (name == "openmp" && options.threads < 0)
        throw std::invalid_argument("OpenMP threads must be zero (runtime default) or positive.");
    if (name == "cuda" && (options.block_x < 1 || options.block_y < 1 || options.block_x > 1024 / options.block_y))
        throw std::invalid_argument("CUDA block dimensions must be positive, with at most 1024 threads per block.");
    if (name != "cuda" && options.density_format != DensityFormat::f32)
        throw std::invalid_argument("--density-format u8 is only supported by the cuda backend.");
    for (const auto& backend : backends) {
        if (name != backend.name) continue;
        const auto reason = unavailable_reason(backend);
        if (!reason.empty()) throw std::invalid_argument("Backend '" + name + "' is unavailable: " + reason + ".");
        return backend.create(options);
    }
    throw std::invalid_argument("Unknown backend '" + name + "'. Use --list-backends to see the backend status.");
}

} // namespace fog
