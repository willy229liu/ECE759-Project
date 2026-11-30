#pragma once

#include "fog/volume.hpp"
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fog {

struct Camera {
    Vec3 origin{3.0f, 1.4f, 3.2f};
    Vec3 target{0, 0, 0};
    Vec3 up{0, 1, 0};
    float vertical_fov_degrees = 42;
};

struct Scene {
    explicit Scene(DensityVolume density) : volume(std::move(density)) {}
    DensityVolume volume;
    Bounds bounds;
    Camera camera;
    Vec3 albedo{0.88f, 0.94f, 1.0f};
    Vec3 light_radiance{7.0f, 6.3f, 5.3f};
    Vec3 direction_to_light{-0.6f, 0.8f, 0.4f};
    float phase_g = 0.25f;
    bool ground = true;
    bool solid_background = false; // false keeps the sky gradient
    Vec3 background_color{0.02f, 0.02f, 0.03f};
    // Viewer-only deformation of the precomputed density field. Zero is the static reference.
    Vec3 density_offset{};
};

Scene make_scene(int volume_size = 64, const std::string& preset = "fog", float density_scale = 1);

struct RenderSettings {
    int width = 720;
    int height = 720;
    float step_size = 0.025f; // world units; the box side length is 2
    float extinction = 3.0f;
};

struct Image {
    int width = 0, height = 0;
    std::vector<Vec3> pixels; // linear RGB, top row first
};
struct RenderStats {
    double render_ms = 0; // pixel loop on CPU, kernel on CUDA
    int cpu_threads = 1; // zero for device rendering
    std::optional<double> kernel_ms = std::nullopt;
    std::optional<double> upload_ms = std::nullopt;
    std::optional<double> download_ms = std::nullopt;
    std::optional<double> convert_ms = std::nullopt; // float -> 8-bit density on the host
};

enum class DensityAccess { global, texture };
// How the CUDA backend stores the density grid on the GPU.
enum class DensityFormat { f32, u8 };
struct BackendOptions {
    int threads = 0; // OpenMP runtime default
    int block_x = 16, block_y = 16;
    DensityAccess density_access = DensityAccess::global;
    DensityFormat density_format = DensityFormat::f32;
};

struct BackendInfo {
    const char* name;
    const char* description;
    std::string unavailable_reason; // empty when ready
};

inline constexpr const char* model_version = "fog-v2";

class Renderer {
public:
    virtual ~Renderer() = default;
    virtual const char* name() const = 0;
    // Synchronous: all pixels must be readable on the host when this returns.
    virtual RenderStats render(const Scene&, const RenderSettings&, Image&) = 0;
};

// Unknown and unavailable backends throw. CPU support is always built in.
std::unique_ptr<Renderer> make_renderer(const std::string& backend = "cpu",
                                        const BackendOptions& options = {});
std::vector<BackendInfo> renderer_backends();
void validate(const Scene&, const RenderSettings&);

// Shared numerical model, also exposed for analytical correctness checks.
float phase_henyey_greenstein(float cosine, float g);
Vec3 integrate_volume(const Ray&, VolumeView, const Bounds&, const RenderSettings&,
                      Vec3 source_radiance, Vec3 background, float max_distance = 1.0e30f,
                      Vec3 density_offset = {});

std::vector<unsigned char> display_rgb8(const Image&, float exposure = 1);
void write_ppm(const Image&, const std::string& path, float exposure = 1);
void write_png(const Image&, const std::string& path, float exposure = 1);
void write_pfm(const Image&, const std::string& path);

} // namespace fog
