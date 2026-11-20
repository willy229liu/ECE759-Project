#pragma once

#include "fog/renderer.hpp"

namespace fog::detail {

constexpr float pi = 3.14159265358979323846f;
constexpr int max_march_steps = 1000000;

// Can be passed by value to a CUDA kernel. Owns no host pointers or buffers.
struct PreparedFrame {
    RenderSettings settings;
    Bounds bounds;
    Vec3 origin, forward, right, up, light, scattering, density_offset;
    float scale, aspect, phase_g;
    bool ground;
    bool solid_background;
    Vec3 background_color;
};

// Host-side validation, camera setup and output allocation for all backends.
PreparedFrame prepare_frame(const Scene&, const RenderSettings&, Image&);

FOG_HOST_DEVICE inline std::size_t pixel_index(int x, int y, int width) {
    return static_cast<std::size_t>(y) * width + x;
}

FOG_HOST_DEVICE inline float phase(float cosine, float g) {
    const float clamped = cosine < -1 ? -1 : (cosine > 1 ? 1 : cosine);
    const float d = 1 + g*g - 2*g*clamped;
    return (1 - g*g) / (4*pi*d*::sqrtf(d));
}

template<class Sampler>
FOG_HOST_DEVICE inline Vec3 march(const Ray& ray, const Sampler& volume, const Bounds& bounds,
                                  const RenderSettings& settings, Vec3 source, Vec3 bg,
                                  float max_distance, Vec3 density_offset) {
    float enter, exit;
    if (!intersect_box(ray, bounds, enter, exit)) return bg;
    if (max_distance < exit) exit = max_distance;
    if (exit <= enter) return bg;
    const Vec3 span = bounds.upper - bounds.lower;
    float transmittance = 1.0f;
    Vec3 color{};
    const bool deform = density_offset.x != 0 || density_offset.y != 0 || density_offset.z != 0;
    // The host validates the box diagonal. Cap a slightly larger result from float rounding.
    const float count = ::ceilf((exit - enter) / settings.step_size);
    const int steps = count > 0 ? static_cast<int>(count < max_march_steps ? count : max_march_steps) : 0;
    for (int i = 0; i < steps; ++i) {
        const float t = enter + i * settings.step_size;
        const float remaining = exit - t;
        const float ds = remaining < settings.step_size ? remaining : settings.step_size;
        if (ds <= 0) break;
        const Vec3 p = ray.origin + ray.direction * (t + 0.5f*ds) - bounds.lower;
        Vec3 uv{p.x/span.x, p.y/span.y, p.z/span.z};
        if (deform) {
            // Smooth displacement vanishes at all box faces, keeping the volume boundary fixed.
            const float envelope = 64*uv.x*(1-uv.x)*uv.y*(1-uv.y)*uv.z*(1-uv.z);
            uv = uv + density_offset*envelope;
        }
        // expm1 preserves the contribution of optically thin segments.
        const float alpha = -::expm1f(-settings.extinction * volume.sample(uv) * ds);
        color = color + source * (transmittance * alpha);
        transmittance *= (1 - alpha);
    }
    return color + bg * transmittance;
}

FOG_HOST_DEVICE inline Vec3 background(const Ray& ray, Vec3 light, bool ground, bool solid, Vec3 solid_color, float& max_distance) {
    max_distance = 1.0e30f;
    if (ground && ray.direction.y < -1.0e-6f) {
        const float t = (-1.08f - ray.origin.y) / ray.direction.y;
        if (t > 0) {
            max_distance = t;
            const Vec3 p = ray.origin + ray.direction * t;
            const bool dark_x = ::fmodf(::floorf(p.x), 2.0f) != 0;
            const bool dark_z = ::fmodf(::floorf(p.z), 2.0f) != 0;
            const Vec3 base = dark_x != dark_z ? Vec3{0.13f,0.18f,0.23f} : Vec3{0.34f,0.40f,0.43f};
            const Vec3 lit = base * (0.3f + 0.7f*(light.y > 0 ? light.y : 0));
            return lerp(lit, {0.35f,0.48f,0.63f}, 1 - ::expf(-0.018f*t));
        }
    }
    if (solid) return solid_color;
    const float sky = 0.5f + 0.5f*ray.direction.y;
    return lerp({0.55f,0.68f,0.83f}, {0.16f,0.30f,0.51f}, sky < 0 ? 0 : (sky > 1 ? 1 : sky));
}

template<class Sampler>
FOG_HOST_DEVICE inline Vec3 shade_pixel(const PreparedFrame& frame, int x, int y, const Sampler& volume) {
    const float u = (2.0f*(x+0.5f)/frame.settings.width - 1)*frame.aspect*frame.scale;
    const float v = (1 - 2.0f*(y+0.5f)/frame.settings.height)*frame.scale;
    const Ray ray{frame.origin, normalized(frame.forward + frame.right*u + frame.up*v)};
    float max_distance;
    const Vec3 bg = background(ray, frame.light, frame.ground, frame.solid_background, frame.background_color, max_distance);
    // Both the camera ray and direction to light are opposite to photon travel.
    const Vec3 source = frame.scattering * phase(dot(ray.direction, frame.light), frame.phase_g);
    return march(ray, volume, frame.bounds, frame.settings, source, bg, max_distance, frame.density_offset);
}

} // namespace fog::detail
