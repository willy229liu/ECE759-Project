#include "fog/renderer.hpp"
#include "fog/frame_meter.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void near(float actual, float expected, float tolerance, const char* message) {
    check(std::isfinite(actual) && std::abs(actual-expected) <= tolerance, message);
}
void near(fog::Vec3 actual, fog::Vec3 expected, float tolerance, const char* message) {
    near(actual.x, expected.x, tolerance, message);
    near(actual.y, expected.y, tolerance, message);
    near(actual.z, expected.z, tolerance, message);
}
template<class F> void rejects(F function, const char* message) {
    try { function(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error(message);
}
} // namespace

int main() {
    try {
        fog::DensityVolume grid(2);
        for (int z = 0; z < 2; ++z)
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x) grid.at(x,y,z) = x+2*y+4*z;
        near(grid.view().sample({0,0,0}), 0, 0, "low corner");
        near(grid.view().sample({1,1,1}), 7, 0, "high corner");
        near(grid.view().sample({0.25f,0.5f,0.75f}), 4.25f, 1e-6f, "trilinear interpolation");
        near(grid.view().sample({-1,2,2}), 6, 0, "clamp-to-edge");

        fog::Bounds bounds;
        float enter, exit;
        const fog::Ray ray{{0,0,-3}, {0,0,1}};
        check(fog::intersect_box(ray, bounds, enter, exit), "box hit");
        near(enter, 2, 0, "box entry"); near(exit, 4, 0, "box exit");
        check(!fog::intersect_box({{2,0,-3},{0,0,1}}, bounds, enter, exit), "parallel miss");
        check(fog::intersect_box({{0,0,0},{1,0,0}}, bounds, enter, exit), "inside ray");
        near(enter, 0, 0, "inside entry"); near(exit, 1, 0, "inside exit");
        check(!fog::intersect_box({{0,0,-3},{0,0,-1}}, bounds, enter, exit), "box behind ray");

        fog::DensityVolume constant(8, 0.35f), empty(8);
        fog::RenderSettings settings;
        settings.step_size = 0.13f; // Does not divide the path length; checks the final partial step.
        settings.extinction = 2;
        const fog::Vec3 source{0.3f,0.6f,0.9f}, bg{0.7f,0.5f,0.2f};
        const float t = std::exp(-2.0f*0.35f*2.0f);
        near(fog::integrate_volume(ray, constant.view(), bounds, settings, source, bg),
             source*(1-t)+bg*t, 2e-6f, "homogeneous analytic solution");
        const float clipped_t = std::exp(-2.0f*0.35f);
        near(fog::integrate_volume(ray, constant.view(), bounds, settings, source, bg, 3),
             source*(1-clipped_t)+bg*clipped_t, 2e-6f, "occluder clips integration");
        near(fog::integrate_volume(ray, constant.view(), bounds, settings, source, bg, 1), bg, 0, "occluder before volume");
        near(fog::integrate_volume(ray, empty.view(), bounds, settings, source, bg), bg, 0, "zero density");
        settings.extinction = 0;
        near(fog::integrate_volume(ray, constant.view(), bounds, settings, source, bg), bg, 0, "zero extinction");
        near(fog::phase_henyey_greenstein(0.3f, 0), 1/(4*3.14159265358979323846f), 1e-7f, "isotropic phase");

        fog::Scene scene{fog::make_volume(16)};
        settings.width = 23; settings.height = 13; settings.step_size = 0.08f; settings.extinction = 3;
        auto cpu = fog::make_renderer("cpu");
        fog::Image a, b;
        const auto stats = cpu->render(scene, settings, a);
        cpu->render(scene, settings, b);
        check(stats.cpu_threads == 1 && stats.render_ms > 0, "single CPU thread and timing");
        check(a.pixels.size() == 23*13 && b.pixels.size() == a.pixels.size(), "image dimensions");
        for (std::size_t i = 0; i < a.pixels.size(); ++i) {
            near(a.pixels[i], b.pixels[i], 0, "repeatability");
            check(a.pixels[i].x >= 0 && a.pixels[i].y >= 0 && a.pixels[i].z >= 0, "nonnegative radiance");
        }
        scene.density_offset = {0.1f, 0.03f, 0};
        cpu->render(scene, settings, b);
        int changed = 0;
        for (std::size_t i = 0; i < a.pixels.size(); ++i)
            if (a.pixels[i].x != b.pixels[i].x) ++changed;
        check(changed > 20, "density animation changes rendered pixels");
        auto backlit = fog::make_scene(8, "uniform");
        backlit.camera.origin = {0, 0, -3};
        backlit.direction_to_light = {0, 0, 1};
        backlit.ground = false;
        auto pixel_settings = settings;
        pixel_settings.width = pixel_settings.height = 1;
        cpu->render(backlit, pixel_settings, a);
        backlit.direction_to_light = {0, 0, -1};
        cpu->render(backlit, pixel_settings, b);
        check(a.pixels.front().x > b.pixels.front().x,
              "positive HG anisotropy brightens forward scattering through backlit fog");

        pixel_settings.step_size = 0.0001f;
        backlit.bounds.upper.z = 1000000;
        rejects([&] { cpu->render(backlit, pixel_settings, a); }, "reject excessive ray step count");
        rejects([&] {
            fog::integrate_volume(ray, constant.view(), backlit.bounds, pixel_settings, source, bg);
        }, "public integrator also rejects excessive step count");

        auto layered = fog::make_scene(16, "layered");
        const auto span = layered.bounds.upper-layered.bounds.lower;
        check(span.x*span.y*span.z > 8, "layered fog has a larger world-space extent");
        cpu->render(layered, settings, b);
        for (const auto pixel : b.pixels) check(fog::finite(pixel), "expanded layered fog remains finite");

        // When built, OpenMP must reproduce the serial image exactly for any team size, including
        // more threads than rows, and with the viewer's density deformation.
        for (const auto& backend : fog::renderer_backends()) {
            if (std::string(backend.name) != "openmp" || !backend.unavailable_reason.empty()) continue;
            for (const fog::Scene* frame_scene : {&layered, &scene}) {
                cpu->render(*frame_scene, settings, a);
                for (int threads : {1, 2, 3, 4, 16}) {
                    fog::BackendOptions options;
                    options.threads = threads;
                    auto openmp = fog::make_renderer("openmp", options);
                    // NaN marks any pixel the parallel loop fails to write.
                    const float nan = std::numeric_limits<float>::quiet_NaN();
                    b.pixels.assign(a.pixels.size(), fog::Vec3{nan, nan, nan});
                    const auto openmp_stats = openmp->render(*frame_scene, settings, b);
                    check(std::string(openmp->name()) == "openmp", "OpenMP backend name");
                    check(openmp_stats.cpu_threads == threads && openmp_stats.render_ms > 0,
                          "OpenMP reports its actual team size and timing");
                    check(b.width == a.width && b.height == a.height && b.pixels.size() == a.pixels.size(),
                          "OpenMP image dimensions");
                    for (std::size_t i = 0; i < a.pixels.size(); ++i)
                        near(b.pixels[i], a.pixels[i], 0, "OpenMP matches the serial image exactly");
                }
            }
            check(fog::make_renderer("openmp")->render(layered, settings, b).cpu_threads >= 1,
                  "OpenMP runtime default team size");
            rejects([] {
                fog::BackendOptions negative;
                negative.threads = -1;
                fog::make_renderer("openmp", negative);
            }, "reject negative OpenMP threads");
            auto invalid = settings;
            invalid.step_size = std::numeric_limits<float>::quiet_NaN();
            rejects([&] { fog::make_renderer("openmp")->render(layered, invalid, b); },
                    "OpenMP validates settings before the parallel region");
        }
        fog::FrameMeter meter;
        for (int i = 0; i < 25; ++i) meter.record(0.02);
        near(static_cast<float>(meter.fps()), 50, 1e-4f, "FPS uses total frame periods");
        near(static_cast<float>(meter.frame_ms()), 20, 1e-4f, "frame milliseconds");
        for (int i = 0; i < 25; ++i) meter.record(0.04);
        near(static_cast<float>(meter.fps()), 25, 1e-4f, "FPS rolling window expires older periods");
        rejects([&] { meter.record(0); }, "reject invalid frame period");
        rejects([] { fog::make_renderer("unknown"); }, "reject unknown backend");
        for (const auto& backend : fog::renderer_backends())
            if (!backend.unavailable_reason.empty())
                rejects([&] { fog::make_renderer(backend.name); }, "reject unavailable backend");
        rejects([] { fog::DensityVolume invalid(1); }, "invalid volume");
        settings.step_size = std::numeric_limits<float>::quiet_NaN();
        rejects([&] { cpu->render(scene, settings, a); }, "NaN step");
        settings.step_size = 0.1f; scene.camera.target = scene.camera.origin;
        rejects([&] { cpu->render(scene, settings, a); }, "degenerate camera");
        std::cout << "Core tests passed: sampling, ray bounds, analytical integration, determinism, validation.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Core test failed: " << e.what() << '\n'; return 1;
    }
}
