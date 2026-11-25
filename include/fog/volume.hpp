#pragma once

#include "fog/math.hpp"
#include <cstddef>
#include <string>
#include <vector>
#include <cstdint>

namespace fog {

// Fetcher::at reads a grid vertex. CUDA point textures and linear memory can
// share the same coordinate mapping and interpolation arithmetic.
template<class Fetcher>
FOG_HOST_DEVICE inline float sample_density(const Fetcher& grid, int size, Vec3 p) {
    const auto coordinate = [size](float u) {
        return (u < 0 ? 0 : (u < 1 ? u : 1)) * (size - 1);
    };
    const float x = coordinate(p.x), y = coordinate(p.y), z = coordinate(p.z);
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y), z0 = static_cast<int>(z);
    const int x1 = x0 < size - 1 ? x0 + 1 : x0;
    const int y1 = y0 < size - 1 ? y0 + 1 : y0;
    const int z1 = z0 < size - 1 ? z0 + 1 : z0;
    const float tx = x - x0, ty = y - y0, tz = z - z0;
    const auto mix = [](float a, float b, float t) { return a * (1 - t) + b * t; };
    return mix(mix(mix(grid.at(x0,y0,z0), grid.at(x1,y0,z0), tx),
                   mix(grid.at(x0,y1,z0), grid.at(x1,y1,z0), tx), ty),
               mix(mix(grid.at(x0,y0,z1), grid.at(x1,y0,z1), tx),
                   mix(grid.at(x0,y1,z1), grid.at(x1,y1,z1), tx), ty), tz);
}

// x varies fastest. Values live at grid vertices, including the box boundaries.
struct VolumeView {
    const float* data;
    int size;
    FOG_HOST_DEVICE float at(int x, int y, int z) const {
        return data[(static_cast<std::size_t>(z) * size + y) * size + x];
    }
    FOG_HOST_DEVICE float sample(Vec3 p) const { return sample_density(*this, size, p); }
};

class DensityVolume {
public:
    explicit DensityVolume(int size, float initial_density = 0);
    int size() const { return size_; }
    uint64_t generation() const { return generation_; }
    void mark_modified();
    VolumeView view() const { return {data_.data(), size_}; }
    float& at(int x, int y, int z) {
        return data_[(static_cast<std::size_t>(z) * size_ + y) * size_ + x];
    }
private:
    int size_;
    std::vector<float> data_;
    uint64_t generation_ = 0;
};

DensityVolume make_volume(int size, const std::string& preset = "fog", float density_scale = 1);

} // namespace fog
