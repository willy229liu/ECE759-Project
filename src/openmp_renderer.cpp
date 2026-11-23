#include "render_backends.hpp"
#include "render_pixel.hpp"
#include <chrono>
#include <omp.h>

namespace fog::detail {
namespace {

class OpenMpRenderer final : public Renderer {
public:
    explicit OpenMpRenderer(int threads) : requested_threads_(threads) {}
    const char* name() const override { return "openmp"; }

    RenderStats render(const Scene& scene, const RenderSettings& settings, Image& image) override {
        // Validation, camera setup and image allocation stay serial and outside the timer.
        const PreparedFrame frame = prepare_frame(scene, settings, image);
        const VolumeView volume = scene.volume.view();
        Vec3* const pixels = image.pixels.data();
        const int width = settings.width, height = settings.height;
        // Zero keeps the runtime default (OMP_NUM_THREADS, otherwise one thread per logical CPU).
        // The num_threads clause leaves the global OpenMP setting untouched for the caller.
        const int team_request = requested_threads_ > 0 ? requested_threads_ : omp_get_max_threads();
        int team_size = 0;
        const auto start = std::chrono::steady_clock::now();
#pragma omp parallel num_threads(team_request)
        {
            // The runtime may form a smaller team than requested; report the size it formed.
            if (omp_get_thread_num() == 0) team_size = omp_get_num_threads();
            // Threads take the next free row. Row cost varies widely (rows that miss the fog box
            // are almost free), so contiguous static blocks leave threads idle; see docs/openmp.md.
            // Every pixel is written by exactly one thread using the serial per-pixel code, so the
            // image matches the serial reference bit for bit for any team size or schedule.
#pragma omp for schedule(dynamic, 1)
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    pixels[pixel_index(x, y, width)] = shade_pixel(frame, x, y, volume);
                }
            }
        }
        const auto stop = std::chrono::steady_clock::now();
        return {std::chrono::duration<double, std::milli>(stop - start).count(), team_size};
    }

private:
    int requested_threads_; // zero delegates to the OpenMP runtime
};

} // namespace

std::string openmp_unavailable_reason() {
    return "";
}

std::unique_ptr<Renderer> make_openmp_renderer(const BackendOptions& options) {
    return std::make_unique<OpenMpRenderer>(options.threads);
}

} // namespace fog::detail
