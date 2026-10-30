#include "fog/volume.hpp"
#include <stdexcept>

namespace fog {

float VolumeView::sample(Vec3 p) const {
    const float x = std::clamp(p.x, 0.0f, 1.0f) * (size - 1);
    const float y = std::clamp(p.y, 0.0f, 1.0f) * (size - 1);
    const float z = std::clamp(p.z, 0.0f, 1.0f) * (size - 1);
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y), z0 = static_cast<int>(z);
    const int x1 = std::min(x0 + 1, size - 1);
    const int y1 = std::min(y0 + 1, size - 1), z1 = std::min(z0 + 1, size - 1);
    const float tx = x - x0, ty = y - y0, tz = z - z0;
    auto mix = [](float a, float b, float t) { return a * (1 - t) + b * t; };
    return mix(mix(mix(at(x0,y0,z0), at(x1,y0,z0), tx),
                   mix(at(x0,y1,z0), at(x1,y1,z0), tx), ty),
               mix(mix(at(x0,y0,z1), at(x1,y0,z1), tx),
                   mix(at(x0,y1,z1), at(x1,y1,z1), tx), ty), tz);
}

DensityVolume::DensityVolume(int size, float initial_density) : size_(size) {
    if (size < 2 || size > 512) throw std::invalid_argument("Volume size must be in [2, 512].");
    if (!std::isfinite(initial_density) || initial_density < 0)
        throw std::invalid_argument("Density must be finite and nonnegative.");
    data_.assign(static_cast<std::size_t>(size) * size * size, initial_density);
}

DensityVolume make_volume(int size, const std::string& preset, float scale) {
    if (!std::isfinite(scale) || scale < 0 || scale > 100)
        throw std::invalid_argument("Density scale must be in [0, 100].");
    if (preset != "fog" && preset != "layered" && preset != "empty" && preset != "uniform")
        throw std::invalid_argument("Scene must be fog, layered, empty, or uniform.");
    DensityVolume volume(size, preset == "uniform" ? 0.35f * scale : 0.0f);
    if (preset != "fog" && preset != "layered") return volume;
    const bool rich = preset == "layered";
    const Vec3 centers[] = {{-0.42f,-0.45f,0.12f}, {0.3f,-0.25f,-0.1f},
                            {-0.05f,0.25f,0.0f}, {0.4f,0.38f,0.3f}};
    const float widths[] = {0.25f, 0.28f, 0.19f, 0.12f};
    const Vec3 cloud_centers[] = {{-0.60f,-0.40f,0.15f}, {0.50f,-0.35f,-0.25f},
        {-0.18f,0.12f,-0.48f}, {0.38f,0.33f,0.36f}, {-0.48f,0.48f,0.30f},
        {0.05f,0.62f,-0.10f}, {0.0f,-0.65f,0.55f}, {0.55f,0.20f,-0.56f}};
    const float cloud_widths[] = {0.18f,0.22f,0.16f,0.15f,0.12f,0.10f,0.20f,0.10f};
    for (int z = 0; z < size; ++z) {
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                Vec3 p{2.0f*x/(size-1)-1, 2.0f*y/(size-1)-1, 2.0f*z/(size-1)-1};
                float density = 0;
                for (int i = 0; i < (rich ? 8 : 4); ++i) {
                    Vec3 q = p - (rich ? cloud_centers[i] : centers[i]);
                    if (rich) q.y *= 1.2f;
                    density += std::exp(-dot(q, q) / (rich ? cloud_widths[i] : widths[i]));
                }
                if (rich) {
                    for (int layer = 0; layer < 3; ++layer) {
                        const float height = -0.62f+0.52f*layer;
                        const float ribbon = p.y-height+0.10f*std::sin(3*p.x+(2+layer)*p.z);
                        density += 0.35f*std::exp(-ribbon*ribbon/0.018f-(p.x*p.x+p.z*p.z)/0.95f);
                    }
                    density = std::max(0.0f, density-0.15f);
                }
                const float detail = 0.72f + 0.20f * std::sin(12*p.x + 3*std::sin(5*p.z))
                                              * std::sin(10*p.y - 4*p.z)
                                              + 0.08f * std::sin(23*p.z + 8*p.x);
                // Taper all six boundaries, avoiding a visible hard box in the fog preset.
                const float edge = std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
                const float taper = std::clamp((1.0f - edge) / 0.18f, 0.0f, 1.0f);
                volume.at(x, y, z) = std::max(0.0f, density * detail * taper * scale);
            }
        }
    }
    return volume;
}

} // namespace fog
