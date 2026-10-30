#include "fog/renderer.hpp"
#include <chrono>
#include <stdexcept>

namespace fog {

Scene make_scene(int volume_size, const std::string& preset, float density_scale) {
    Scene scene{make_volume(volume_size, preset, density_scale)};
    if (preset == "layered") {
        scene.bounds = {{-2.0f,-1.0f,-2.0f}, {2.0f,2.2f,2.0f}};
        scene.camera.origin = {4.1f,2.3f,4.6f};
        scene.camera.target = {0,0.45f,0};
    }
    return scene;
}

void validate(const Scene& scene, const RenderSettings& settings) {
    if (!finite(scene.density_offset)) throw std::invalid_argument("Density offset must be finite.");
    if (settings.width < 1 || settings.width > 8192 || settings.height < 1 || settings.height > 8192)
        throw std::invalid_argument("Image dimensions must be in [1, 8192].");
    if (!std::isfinite(settings.step_size) || settings.step_size < 0.0001f || settings.step_size > 2)
        throw std::invalid_argument("Step size must be finite and in [0.0001, 2].");
    if (!std::isfinite(settings.extinction) || settings.extinction < 0 || settings.extinction > 100)
        throw std::invalid_argument("Extinction must be finite and in [0, 100].");
    const Vec3 span = scene.bounds.upper - scene.bounds.lower;
    if (!finite(span) || span.x <= 0 || span.y <= 0 || span.z <= 0 ||
        !finite(scene.bounds.lower) || !finite(scene.bounds.upper))
        throw std::invalid_argument("Volume bounds must be finite with positive extents.");
    const Camera& c = scene.camera;
    const Vec3 forward = c.target - c.origin;
    const Vec3 right = cross(forward, c.up);
    if (!finite(c.origin) || !finite(c.target) || !finite(c.up) ||
        dot(forward, forward) < 1.0e-10f || dot(right, right) < 1.0e-10f ||
        !std::isfinite(c.vertical_fov_degrees) || c.vertical_fov_degrees <= 0 || c.vertical_fov_degrees >= 179)
        throw std::invalid_argument("Camera must have a valid direction, up vector, and field of view.");
    if (!finite(scene.direction_to_light) || dot(scene.direction_to_light, scene.direction_to_light) < 1.0e-10f ||
        !std::isfinite(scene.phase_g) || std::abs(scene.phase_g) >= 0.99f)
        throw std::invalid_argument("Light direction and phase anisotropy are invalid.");
    for (int axis = 0; axis < 3; ++axis) {
        const float a = component(scene.albedo, axis), l = component(scene.light_radiance, axis);
        if (!std::isfinite(a) || a < 0 || a > 1 || !std::isfinite(l) || l < 0)
            throw std::invalid_argument("Albedo must be in [0,1] and light radiance must be nonnegative.");
    }
}

float phase_henyey_greenstein(float cosine, float g) {
    constexpr float pi = 3.14159265358979323846f;
    const float d = 1 + g*g - 2*g*std::clamp(cosine, -1.0f, 1.0f);
    return (1 - g*g) / (4*pi*d*std::sqrt(d));
}

Vec3 integrate_volume(const Ray& ray, VolumeView volume, const Bounds& bounds,
                      const RenderSettings& settings, Vec3 source, Vec3 background, float max_distance,
                      Vec3 density_offset) {
    float enter, exit;
    if (!intersect_box(ray, bounds, enter, exit)) return background;
    exit = std::min(exit, max_distance);
    const Vec3 span = bounds.upper - bounds.lower;
    float transmittance = 1.0f;
    Vec3 color{};
    const bool deform = density_offset.x != 0 || density_offset.y != 0 || density_offset.z != 0;
    // Integer step indexing avoids accumulating a float t until it stops advancing.
    const int steps = static_cast<int>(std::ceil(std::max(0.0f, exit - enter) / settings.step_size));
    for (int i = 0; i < steps; ++i) {
        const float t = enter + i * settings.step_size;
        const float ds = std::min(settings.step_size, exit - t);
        if (ds <= 0) break;
        const Vec3 p = ray.origin + ray.direction * (t + 0.5f*ds) - bounds.lower;
        Vec3 uv{p.x/span.x, p.y/span.y, p.z/span.z};
        if (deform) {
            // Smooth displacement vanishes at all box faces, keeping the volume boundary fixed.
            const float envelope = 64*uv.x*(1-uv.x)*uv.y*(1-uv.y)*uv.z*(1-uv.z);
            uv = uv + density_offset*envelope;
        }
        const float density = volume.sample(uv);
        // expm1 preserves the contribution of optically thin segments.
        const float alpha = -std::expm1(-settings.extinction * density * ds);
        color = color + source * (transmittance * alpha);
        transmittance *= (1 - alpha);
    }
    return color + background * transmittance;
}

namespace {

Vec3 background(const Ray& ray, Vec3 light_direction, bool ground, float& max_distance) {
    max_distance = 1.0e30f;
    if (ground && ray.direction.y < -1.0e-6f) {
        const float t = (-1.08f - ray.origin.y) / ray.direction.y;
        if (t > 0) {
            max_distance = t;
            const Vec3 p = ray.origin + ray.direction * t;
            // Procedural floor provides a depth cue; it is not part of the density volume.
            const bool dark = (static_cast<long long>(std::floor(p.x)) +
                               static_cast<long long>(std::floor(p.z))) % 2 != 0;
            const Vec3 base = dark ? Vec3{0.13f,0.18f,0.23f} : Vec3{0.34f,0.40f,0.43f};
            const Vec3 lit = base * (0.3f + 0.7f*std::max(0.0f, light_direction.y));
            const float haze = 1 - std::exp(-0.018f*t);
            return lerp(lit, {0.35f,0.48f,0.63f}, haze);
        }
    }
    return lerp({0.55f,0.68f,0.83f}, {0.16f,0.30f,0.51f}, std::clamp(0.5f+0.5f*ray.direction.y, 0.0f, 1.0f));
}

class CpuRenderer final : public Renderer {
public:
    const char* name() const override { return "cpu"; }
    RenderStats render(const Scene& scene, const RenderSettings& settings, Image& image) override {
        validate(scene, settings);
        image.width = settings.width;
        image.height = settings.height;
        // Allocation belongs to setup, outside the timed ray-marching loop.
        image.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
        const Vec3 forward = normalized(scene.camera.target - scene.camera.origin);
        const Vec3 right = normalized(cross(forward, scene.camera.up));
        const Vec3 up = cross(right, forward);
        const Vec3 light = normalized(scene.direction_to_light);
        constexpr float pi = 3.14159265358979323846f;
        const float scale = std::tan(scene.camera.vertical_fov_degrees * pi / 360);
        const float aspect = static_cast<float>(image.width) / image.height;
        const auto start = std::chrono::steady_clock::now();
        // Exactly one calling CPU thread; no OpenMP, thread pool, or parallel algorithms.
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const float u = (2.0f*(x+0.5f)/image.width - 1)*aspect*scale;
                const float v = (1 - 2.0f*(y+0.5f)/image.height)*scale;
                const Ray ray{scene.camera.origin, normalized(forward + right*u + up*v)};
                float max_distance;
                const Vec3 bg = background(ray, light, scene.ground, max_distance);
                const float phase = phase_henyey_greenstein(dot(ray.direction * -1.0f, light), scene.phase_g);
                const Vec3 source = scene.albedo * scene.light_radiance * phase;
                image.pixels[static_cast<std::size_t>(y)*image.width+x] =
                    integrate_volume(ray, scene.volume.view(), scene.bounds, settings, source, bg,
                                     max_distance, scene.density_offset);
            }
        }
        return {std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count(), 1};
    }
};

} // namespace

std::unique_ptr<Renderer> make_renderer(const std::string& backend) {
    if (backend == "cpu") return std::make_unique<CpuRenderer>();
    throw std::invalid_argument("Backend '" + backend + "' is unavailable. This basic version supports cpu only.");
}

} // namespace fog
