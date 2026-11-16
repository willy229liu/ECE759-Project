#pragma once

#include <algorithm>
#include <cmath>

#if defined(__CUDACC__) || defined(__CUDA__)
#define FOG_HOST_DEVICE __host__ __device__
#else
#define FOG_HOST_DEVICE
#endif

namespace fog {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
FOG_HOST_DEVICE inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
FOG_HOST_DEVICE inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
FOG_HOST_DEVICE inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
FOG_HOST_DEVICE inline Vec3 operator*(float s, Vec3 a) { return a * s; }
FOG_HOST_DEVICE inline Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
FOG_HOST_DEVICE inline Vec3 operator/(Vec3 a, float s) { return a * (1.0f / s); }
FOG_HOST_DEVICE inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
FOG_HOST_DEVICE inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
FOG_HOST_DEVICE inline Vec3 normalized(Vec3 v) { return v / ::sqrtf(dot(v, v)); }
FOG_HOST_DEVICE inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a * (1 - t) + b * t; }
inline bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
FOG_HOST_DEVICE inline float component(Vec3 v, int axis) { return axis == 0 ? v.x : (axis == 1 ? v.y : v.z); }

struct Ray { Vec3 origin, direction; }; // direction must have unit length
struct Bounds { Vec3 lower{-1, -1, -1}, upper{1, 1, 1}; };

// Slab intersection handles parallel rays explicitly (no division by zero).
FOG_HOST_DEVICE inline bool intersect_box(const Ray& ray, const Bounds& box, float& enter, float& exit) {
    enter = 0.0f;
    exit = 1.0e30f;
    for (int axis = 0; axis < 3; ++axis) {
        const float o = component(ray.origin, axis), d = component(ray.direction, axis);
        const float lo = component(box.lower, axis), hi = component(box.upper, axis);
        if (::fabsf(d) < 1.0e-8f) {
            if (o < lo || o > hi) return false;
            continue;
        }
        float a = (lo - o) / d, b = (hi - o) / d;
        if (a > b) { const float tmp = a; a = b; b = tmp; }
        enter = enter < a ? a : enter;
        exit = b < exit ? b : exit;
        if (exit <= enter) return false;
    }
    return true;
}

} // namespace fog
