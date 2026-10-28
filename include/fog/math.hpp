#pragma once

#include <algorithm>
#include <cmath>

namespace fog {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, Vec3 a) { return a * s; }
inline Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3 operator/(Vec3 a, float s) { return a * (1.0f / s); }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 normalized(Vec3 v) { return v / std::sqrt(dot(v, v)); }
inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a * (1 - t) + b * t; }
inline bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline float component(Vec3 v, int axis) { return axis == 0 ? v.x : (axis == 1 ? v.y : v.z); }

struct Ray { Vec3 origin, direction; }; // direction must have unit length
struct Bounds { Vec3 lower{-1, -1, -1}, upper{1, 1, 1}; };

// Slab intersection handles parallel rays explicitly (no division by zero).
inline bool intersect_box(const Ray& ray, const Bounds& box, float& enter, float& exit) {
    enter = 0.0f;
    exit = 1.0e30f;
    for (int axis = 0; axis < 3; ++axis) {
        const float o = component(ray.origin, axis), d = component(ray.direction, axis);
        const float lo = component(box.lower, axis), hi = component(box.upper, axis);
        if (std::abs(d) < 1.0e-8f) {
            if (o < lo || o > hi) return false;
            continue;
        }
        float a = (lo - o) / d, b = (hi - o) / d;
        if (a > b) std::swap(a, b);
        enter = std::max(enter, a);
        exit = std::min(exit, b);
        if (exit <= enter) return false;
    }
    return true;
}

} // namespace fog
