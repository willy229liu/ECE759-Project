#pragma once

#include "fog/math.hpp"
#include <cstddef>
#include <string>
#include <vector>

namespace fog {

// x varies fastest. Values live at grid vertices, including the box boundaries.
struct VolumeView {
    const float* data;
    int size;
    float at(int x, int y, int z) const {
        return data[(static_cast<std::size_t>(z) * size + y) * size + x];
    }
    // p is in [0,1]^3; clamp-to-edge plus manual trilinear interpolation.
    float sample(Vec3 p) const;
};

class DensityVolume {
public:
    explicit DensityVolume(int size, float initial_density = 0);
    int size() const { return size_; }
    VolumeView view() const { return {data_.data(), size_}; }
    float& at(int x, int y, int z) {
        return data_[(static_cast<std::size_t>(z) * size_ + y) * size_ + x];
    }
private:
    int size_;
    std::vector<float> data_;
};

DensityVolume make_volume(int size, const std::string& preset = "fog", float density_scale = 1);

} // namespace fog
