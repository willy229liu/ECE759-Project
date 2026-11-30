#include "fog/volume.hpp"
#include <stdexcept>
#include <atomic>
#include <cstdint>

namespace fog {

namespace {
std::atomic<uint64_t> next_volume_generation{1};
}

void DensityVolume::mark_modified() {
    generation_ = next_volume_generation.fetch_add(1, std::memory_order_relaxed);
}

DensityVolume::DensityVolume(int size, float initial_density) : size_(size) {
    if (size < 2 || size > 512) throw std::invalid_argument("Volume size must be in [2, 512].");
    if (!std::isfinite(initial_density) || initial_density < 0)
        throw std::invalid_argument("Density must be finite and nonnegative.");
    data_.assign(static_cast<std::size_t>(size) * size * size, initial_density);
}

float quantize_u8(const VolumeView& volume, std::vector<std::uint8_t>& out) {
    const std::size_t n = static_cast<std::size_t>(volume.size);
    const std::size_t count = n * n * n;

    float max_density = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (volume.data[i] > max_density) max_density = volume.data[i];
    }

    out.resize(count);
    if (max_density <= 0) {
        // Empty volume: every byte is 0 and the scale does not matter.
        for (std::size_t i = 0; i < count; ++i) out[i] = 0;
        return 0;
    }

    // Round to the nearest of the 256 levels.
    for (std::size_t i = 0; i < count; ++i) {
        const float level = volume.data[i] / max_density * 255.0f + 0.5f;
        int q = static_cast<int>(level);
        if (q > 255) q = 255;
        if (q < 0) q = 0;
        out[i] = static_cast<std::uint8_t>(q);
    }
    return max_density / 255.0f;
}

DensityVolume make_volume(int size, const std::string& preset, float scale) {
    if (!std::isfinite(scale) || scale < 0 || scale > 100)
        throw std::invalid_argument("Density scale must be in [0, 100].");
    if (preset != "fog" && preset != "layered" && preset != "empty" && preset != "uniform")
        throw std::invalid_argument("Scene must be fog, layered, empty, or uniform.");
    DensityVolume volume(size, preset == "uniform" ? 0.35f * scale : 0.0f);
    if (preset != "fog" && preset != "layered") {
        volume.mark_modified();
        return volume;
    }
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
    volume.mark_modified();
    return volume;
}

} // namespace fog
