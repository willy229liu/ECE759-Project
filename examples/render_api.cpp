#include "fog/renderer.hpp"
#include <iostream>

int main() {
    // This is the complete public API needed by a future viewer or application.
    fog::Scene scene{fog::make_volume(64)};
    fog::RenderSettings settings;
    settings.width = 360;
    settings.height = 360;
    auto renderer = fog::make_renderer("cpu");
    fog::Image image;
    const auto stats = renderer->render(scene, settings, image);
    fog::write_ppm(image, "outputs/api_example.ppm", 1.3f);
    std::cout << "Rendered on " << stats.cpu_threads << " CPU thread in " << stats.render_ms << " ms\n";
}
