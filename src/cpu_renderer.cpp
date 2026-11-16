#include "render_backends.hpp"
#include "render_pixel.hpp"
#include <chrono>

namespace fog::detail {
namespace {

class CpuRenderer final : public Renderer {
public:
    const char* name() const override { return "cpu"; }
    RenderStats render(const Scene& scene, const RenderSettings& settings, Image& image) override {
        const PreparedFrame frame = prepare_frame(scene, settings, image);
        const VolumeView volume = scene.volume.view();
        const auto start = std::chrono::steady_clock::now();
        // One calling thread. The parallel backends share only the per-pixel code.
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                image.pixels[pixel_index(x, y, image.width)] = shade_pixel(frame, x, y, volume);
            }
        }
        return {std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count(), 1};
    }
};

} // namespace

std::unique_ptr<Renderer> make_cpu_renderer() {
    return std::make_unique<CpuRenderer>();
}

} // namespace fog::detail
