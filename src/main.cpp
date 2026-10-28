#include "fog/renderer.hpp"
#include "fog/build_info.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using Clock = std::chrono::steady_clock;
double elapsed_ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
struct Options {
    fog::RenderSettings render;
    std::string backend = "cpu", scene = "fog", camera = "angled";
    std::string output = "outputs/fog.ppm", linear_output, metrics;
    int volume_size = 64, warmup = 0, repeats = 1;
    float density = 1, exposure = 1.3f;
    bool ground = true;
};
int integer(const std::string& value) {
    std::size_t end;
    const int result = std::stoi(value, &end);
    if (end != value.size()) throw std::invalid_argument("Invalid integer: " + value);
    return result;
}
float number(const std::string& value) {
    std::size_t end;
    const float result = std::stof(value, &end);
    if (end != value.size() || !std::isfinite(result)) throw std::invalid_argument("Invalid number: " + value);
    return result;
}
void help() {
    std::cout << R"(Single-threaded CPU volumetric fog renderer
Usage: fog_render [options]
  --backend cpu                 Only the serial CPU backend is implemented
  --scene fog|empty|uniform      Deterministic density preset (default fog)
  --camera angled|front         Fixed camera preset (default angled)
  --width N --height N          Image dimensions (default 640 x 360)
  --volume-size N               Cubic density grid, 2..512 (default 64)
  --step-size F                 World-space march step (default 0.025)
  --extinction F                Extinction coefficient (default 3)
  --density F                   Density multiplier (default 1)
  --exposure F                  Display transform only (default 1.3)
  --no-ground                   Show the volume against the sky
  --warmup N --repeats N         Untimed warmups and timed renders (default 0, 1)
  --output PATH.ppm|PATH.png    Display RGB image (default outputs/fog.ppm)
  --linear-output PATH.pfm       Optional linear RGB reference image
  --metrics PATH.json            Optional settings and raw timing measurements
  --list-backends                List implemented backends
  --help                        Show this help
)";
}

Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string key = argv[i];
        if (key == "--no-ground") { o.ground = false; continue; }
        if (i + 1 >= argc) throw std::invalid_argument("Missing value for " + key);
        const std::string value = argv[++i];
        if (key == "--backend") o.backend = value;
        else if (key == "--scene") o.scene = value;
        else if (key == "--camera") o.camera = value;
        else if (key == "--width") o.render.width = integer(value);
        else if (key == "--height") o.render.height = integer(value);
        else if (key == "--volume-size") o.volume_size = integer(value);
        else if (key == "--step-size") o.render.step_size = number(value);
        else if (key == "--extinction") o.render.extinction = number(value);
        else if (key == "--density") o.density = number(value);
        else if (key == "--exposure") o.exposure = number(value);
        else if (key == "--warmup") o.warmup = integer(value);
        else if (key == "--repeats") o.repeats = integer(value);
        else if (key == "--output") o.output = value;
        else if (key == "--linear-output") o.linear_output = value;
        else if (key == "--metrics") o.metrics = value;
        else throw std::invalid_argument("Unknown option: " + key);
    }
    if (o.camera != "angled" && o.camera != "front") throw std::invalid_argument("Camera must be angled or front.");
    if (o.repeats < 1 || o.repeats > 10000 || o.warmup < 0 || o.warmup > 10000)
        throw std::invalid_argument("Repeats must be in [1, 10000], warmup in [0, 10000].");
    if (o.exposure <= 0 || o.exposure > 100) throw std::invalid_argument("Exposure must be in (0,100].");
    const auto extension = std::filesystem::path(o.output).extension();
    if (extension != ".ppm" && extension != ".png") throw std::invalid_argument("Output must end in .ppm or .png.");
    if (!o.linear_output.empty() && std::filesystem::path(o.linear_output).extension() != ".pfm")
        throw std::invalid_argument("Linear output must end in .pfm.");
    if (!o.metrics.empty() && std::filesystem::path(o.metrics).extension() != ".json")
        throw std::invalid_argument("Metrics must end in .json.");
    return o;
}
double quantile(std::vector<double> values, double p) {
    std::sort(values.begin(), values.end());
    const double position = (values.size() - 1)*p;
    const auto lo = static_cast<std::size_t>(position);
    const auto hi = std::min(lo + 1, values.size() - 1);
    return values[lo] + (position-lo)*(values[hi]-values[lo]);
}
std::string json_string(const std::string& text) {
    std::string result = "\"";
    for (unsigned char c : text) {
        if (c == '\\' || c == '"') { result += '\\'; result += static_cast<char>(c); }
        else if (c < 32) {
            const char hex[] = "0123456789abcdef";
            result += "\\u00"; result += hex[c >> 4]; result += hex[c & 15];
        } else result += static_cast<char>(c);
    }
    return result + "\"";
}
void write_metrics(const Options& o, const std::vector<double>& times,
                   const std::vector<double>& wall, double setup) {
    if (o.metrics.empty()) return;
    const auto parent = std::filesystem::path(o.metrics).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent);
    std::ofstream out(o.metrics);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << std::setprecision(10)
        << "{\n  \"schema_version\": 1,\n  \"model_version\": \"fog-v1\",\n  \"backend\": \"cpu\",\n  \"cpu_threads\": 1,\n"
        << "  \"compiler\": " << json_string(fog::compiler_version()) << ",\n"
        << "  \"scene\": " << json_string(o.scene) << ",\n  \"camera\": " << json_string(o.camera) << ",\n"
        << "  \"width\": " << o.render.width << ",\n  \"height\": " << o.render.height << ",\n"
        << "  \"volume_size\": " << o.volume_size << ",\n  \"step_size\": " << o.render.step_size << ",\n"
        << "  \"extinction\": " << o.render.extinction << ",\n  \"density_scale\": " << o.density << ",\n"
        << "  \"exposure\": " << o.exposure << ",\n  \"ground\": " << (o.ground ? "true" : "false") << ",\n"
        << "  \"warmup\": " << o.warmup << ",\n  \"repeats\": " << o.repeats << ",\n"
        << "  \"scene_setup_ms\": " << setup << ",\n  \"render_median_ms\": " << quantile(times, 0.5) << ",\n"
        << "  \"render_iqr_ms\": " << quantile(times, 0.75)-quantile(times, 0.25) << ",\n"
        << "  \"output\": " << json_string(o.output) << ",\n  \"linear_output\": " << json_string(o.linear_output) << ",\n"
        << "  \"samples\": [\n";
    for (std::size_t i = 0; i < times.size(); ++i)
        out << "    {\"render_ms\": " << times[i] << ", \"call_wall_ms\": " << wall[i] << "}"
            << (i+1 == times.size() ? "\n" : ",\n");
    out << "  ]\n}\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") { help(); return 0; }
        if (argc == 2 && std::string(argv[1]) == "--list-backends") {
            std::cout << "cpu: single-threaded C++ reference renderer\n"; return 0;
        }
        const Options o = parse(argc, argv);
        auto renderer = fog::make_renderer(o.backend);
        const auto setup_start = Clock::now();
        fog::Scene scene{fog::make_volume(o.volume_size, o.scene, o.density)};
        scene.ground = o.ground;
        if (o.camera == "front") scene.camera.origin = {0, 0.15f, 3.4f};
        fog::validate(scene, o.render);
        const double setup_ms = elapsed_ms(setup_start);
        fog::Image image;
        for (int i = 0; i < o.warmup; ++i) renderer->render(scene, o.render, image);
        std::vector<double> times, wall;
        for (int i = 0; i < o.repeats; ++i) {
            const auto start = Clock::now();
            const auto stats = renderer->render(scene, o.render, image);
            wall.push_back(elapsed_ms(start));
            times.push_back(stats.render_ms);
        }
        if (std::filesystem::path(o.output).extension() == ".png") fog::write_png(image, o.output, o.exposure);
        else fog::write_ppm(image, o.output, o.exposure);
        if (!o.linear_output.empty()) fog::write_pfm(image, o.linear_output);
        write_metrics(o, times, wall, setup_ms);
        const double median = quantile(times, 0.5);
        std::cout << std::fixed << std::setprecision(3)
                  << "Backend: cpu | CPU threads: 1\nImage: " << o.render.width << " x " << o.render.height
                  << " | Volume: " << o.volume_size << "^3 | Step: " << o.render.step_size
                  << "\nScene setup: " << setup_ms << " ms\nRender median: " << median
                  << " ms | IQR: " << quantile(times, 0.75)-quantile(times, 0.25)
                  << " ms | Renders: " << o.repeats << "\nImage written: " << o.output << "\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\nUse --help for usage.\n";
        return 1;
    }
}
