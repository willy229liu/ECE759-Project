#include "render_pixel.hpp"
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

namespace {
void validate_march(const Bounds& bounds, float step_size) {
    const Vec3 span = bounds.upper - bounds.lower;
    if (!finite(span) || span.x <= 0 || span.y <= 0 || span.z <= 0)
        throw std::invalid_argument("Volume bounds must be finite with positive extents.");
    if (!std::isfinite(step_size) || step_size <= 0)
        throw std::invalid_argument("Step size must be finite and positive.");
    const double diagonal = std::hypot(span.x, span.y, span.z);
    if (diagonal / step_size > detail::max_march_steps)
        throw std::invalid_argument("Volume bounds and step size allow more than 1000000 ray steps.");
}
} // namespace

void validate(const Scene& scene, const RenderSettings& settings) {
    if (!finite(scene.density_offset)) throw std::invalid_argument("Density offset must be finite.");
    if (settings.width < 1 || settings.width > 8192 || settings.height < 1 || settings.height > 8192)
        throw std::invalid_argument("Image dimensions must be in [1, 8192].");
    if (!std::isfinite(settings.step_size) || settings.step_size < 0.0001f || settings.step_size > 2)
        throw std::invalid_argument("Step size must be finite and in [0.0001, 2].");
    if (!std::isfinite(settings.extinction) || settings.extinction < 0 || settings.extinction > 100)
        throw std::invalid_argument("Extinction must be finite and in [0, 100].");
    validate_march(scene.bounds, settings.step_size);
    const Camera& c = scene.camera;
    const Vec3 forward = c.target - c.origin;
    const Vec3 right = cross(forward, c.up);
    const float forward_sq = dot(forward, forward), right_sq = dot(right, right);
    if (!std::isfinite(forward_sq) || !std::isfinite(right_sq) || !finite(c.origin) || !finite(c.target) || !finite(c.up) ||
        forward_sq < 1.0e-10f || right_sq < 1.0e-10f ||
        !std::isfinite(c.vertical_fov_degrees) || c.vertical_fov_degrees <= 0 || c.vertical_fov_degrees >= 179)
        throw std::invalid_argument("Camera must have a valid direction, up vector, and field of view.");
    const float light_sq = dot(scene.direction_to_light, scene.direction_to_light);
    if (!std::isfinite(light_sq) || light_sq < 1.0e-10f ||
        !std::isfinite(scene.phase_g) || std::abs(scene.phase_g) >= 0.99f)
        throw std::invalid_argument("Light direction and phase anisotropy are invalid.");
    for (int axis = 0; axis < 3; ++axis) {
        const float a = component(scene.albedo, axis), l = component(scene.light_radiance, axis);
        if (!std::isfinite(a) || a < 0 || a > 1 || !std::isfinite(l) || l < 0)
            throw std::invalid_argument("Albedo must be in [0,1] and light radiance must be nonnegative.");
    }
}

float phase_henyey_greenstein(float cosine, float g) {
    return detail::phase(cosine, g);
}

Vec3 integrate_volume(const Ray& ray, VolumeView volume, const Bounds& bounds,
                      const RenderSettings& settings, Vec3 source, Vec3 background, float max_distance,
                      Vec3 density_offset) {
    validate_march(bounds, settings.step_size);
    return detail::march(ray, volume, bounds, settings, source, background, max_distance, density_offset);
}

namespace detail {
PreparedFrame prepare_frame(const Scene& scene, const RenderSettings& settings, Image& image) {
    validate(scene, settings);
    image.pixels.resize(static_cast<std::size_t>(settings.width) * settings.height);
    image.width = settings.width;
    image.height = settings.height;

    const Vec3 forward = normalized(scene.camera.target - scene.camera.origin);
    const Vec3 right = normalized(cross(forward, scene.camera.up));
    const Vec3 up = cross(right, forward);
    const float scale = std::tan(scene.camera.vertical_fov_degrees * pi / 360);
    return {settings, scene.bounds, scene.camera.origin, forward, right, up,
            normalized(scene.direction_to_light), scene.albedo * scene.light_radiance,
            scene.density_offset, scale, static_cast<float>(settings.width) / settings.height,
            scene.phase_g, scene.ground,
            scene.solid_background, scene.background_color};
}
} // namespace detail

} // namespace fog
