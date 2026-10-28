#include "fog/build_info.hpp"
#include "fog/frame_meter.hpp"
#include "fog/renderer.hpp"
#include "opengl_presenter.hpp"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl2.h"
#include <GLFW/glfw3.h>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using Clock = std::chrono::steady_clock;
struct Options {
    std::string backend = "cpu", capture, stats;
    std::filesystem::path output_dir;
    int frames = 0;
    bool paused = false;
};
Options options(int argc, char** argv) {
    Options o;
#ifdef _WIN32
    const char* home_directory = std::getenv("USERPROFILE");
#else
    const char* home_directory = std::getenv("HOME");
#endif
    o.output_dir = home_directory ? std::filesystem::path(home_directory)/"Pictures"/"FogLab" : "outputs";
    for (int i = 1; i < argc; ++i) {
        const std::string key = argv[i];
        if (key == "--paused") { o.paused = true; continue; }
        if (i+1 == argc) throw std::invalid_argument("Missing value for " + key);
        const std::string value = argv[++i];
        if (key == "--backend") o.backend = value;
        else if (key == "--capture") o.capture = value;
        else if (key == "--stats") o.stats = value;
        else if (key == "--output-dir") o.output_dir = value;
        else if (key == "--frames") {
            std::size_t end;
            o.frames = std::stoi(value, &end);
            if (end != value.size() || o.frames < 1) throw std::invalid_argument("Frames must be a positive integer.");
        } else throw std::invalid_argument("Unknown option: " + key);
    }
    return o;
}

void theme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = {22,18}; s.FramePadding = {10,7}; s.ItemSpacing = {10,10};
    s.WindowRounding = 0; s.ChildRounding = 10; s.FrameRounding = 6; s.GrabRounding = 6;
    s.WindowBorderSize = 0; s.ChildBorderSize = 1;
    s.Colors[ImGuiCol_WindowBg] = {0.045f,0.063f,0.086f,1};
    s.Colors[ImGuiCol_ChildBg] = {0.067f,0.086f,0.114f,1};
    s.Colors[ImGuiCol_Border] = {0.13f,0.18f,0.23f,1};
    s.Colors[ImGuiCol_FrameBg] = {0.11f,0.15f,0.20f,1};
    s.Colors[ImGuiCol_FrameBgHovered] = {0.15f,0.22f,0.28f,1};
    s.Colors[ImGuiCol_Button] = {0.09f,0.25f,0.29f,1};
    s.Colors[ImGuiCol_ButtonHovered] = {0.13f,0.37f,0.40f,1};
    s.Colors[ImGuiCol_ButtonActive] = {0.16f,0.45f,0.47f,1};
    s.Colors[ImGuiCol_SliderGrab] = {0.31f,0.78f,0.73f,1};
    s.Colors[ImGuiCol_SliderGrabActive] = {0.48f,0.94f,0.86f,1};
    s.Colors[ImGuiCol_CheckMark] = {0.40f,0.87f,0.79f,1};
    s.Colors[ImGuiCol_Text] = {0.88f,0.93f,0.96f,1};
    s.Colors[ImGuiCol_TextDisabled] = {0.48f,0.59f,0.67f,1};
}

struct Sample { double render_ms, call_ms, work_ms, simulation_time; std::uint64_t hash; };

struct App {
    explicit App(const Options& o) : renderer(fog::make_renderer(o.backend)), paused(o.paused) {}
    fog::Scene scene{fog::make_volume(64)};
    fog::RenderSettings settings;
    std::unique_ptr<fog::Renderer> renderer;
    fog::Image image;
    fog::FrameMeter meter;
    fog::RenderStats render_stats;
    float yaw = 0.753f, pitch = 0.309f, distance = 4.6f, exposure = 1.3f;
    float light_intensity = 11.0f;
    double time = 0;
    bool paused = false, orbit = true, animate = true;
    int quality = 1, volume = 0, preset = 0;
    std::string status = "Drag the scene to look around.";
    double notice_until = 0;
    void reset_camera() { yaw = 0.753f; pitch = 0.309f; distance = 4.6f; }
    void regenerate() {
        const int sizes[] = {64,128,256};
        const char* presets[] = {"fog","uniform","empty"};
        scene.volume = fog::make_volume(sizes[volume], presets[preset]);
    }
    void tick(double dt) {
        if (!paused) {
            time += dt;
            if (orbit) yaw += static_cast<float>(dt)*0.18f;
        }
        scene.camera.origin = {distance*std::cos(pitch)*std::sin(yaw), distance*std::sin(pitch),
                               distance*std::cos(pitch)*std::cos(yaw)};
        scene.density_offset = animate ? fog::Vec3{0.14f*static_cast<float>(std::sin(time*0.75)),
            0.08f*static_cast<float>(std::sin(time*0.53)), 0.12f*static_cast<float>(std::sin(time*0.63))} : fog::Vec3{};
        scene.light_radiance = {light_intensity, light_intensity*0.97f, light_intensity*0.90f};
        const int widths[] = {320,640,960};
        settings.width = widths[quality]; settings.height = settings.width*9/16;
    }
};

void section(const char* title) {
    ImGui::Spacing(); ImGui::TextDisabled("%s", title); ImGui::Separator();
}

void draw_ui(App& app, fog::OpenGLPresenter& presenter, const Options& opts) {
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("Fog Lab", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::SetWindowFontScale(1.65f); ImGui::TextUnformatted("FOG LAB"); ImGui::SetWindowFontScale(1);
    ImGui::SameLine(); ImGui::TextDisabled("   VOLUMETRIC RENDERING");
    ImGui::SameLine(ImGui::GetWindowWidth()-260);
    ImGui::TextColored({0.4f,0.87f,0.79f,1}, "BACKEND: %s", app.renderer->name());
    ImGui::Separator();

    const float panel_width = 290;
    const ImVec2 available = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("Scene", {available.x-panel_width-14, available.y-31}, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextDisabled("LIVE SCENE"); ImGui::SameLine();
    ImGui::TextColored({0.4f,0.87f,0.79f,1}, "%s", app.paused ? "  PAUSED" : "  PLAYING");
    const ImVec2 region = ImGui::GetContentRegionAvail();
    float w = region.x, h = w*9/16;
    if (h > region.y) { h = region.y; w = h*16/9; }
    const ImVec2 start = ImGui::GetCursorPos();
    ImGui::SetCursorPos({start.x+(region.x-w)*0.5f, start.y+(region.y-h)*0.5f});
    ImGui::Image(static_cast<ImTextureID>(presenter.texture()), {w,h});
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
            app.yaw -= io.MouseDelta.x*0.008f;
            app.pitch = std::clamp(app.pitch+io.MouseDelta.y*0.006f, -0.1f, 1.3f);
            app.orbit = false;
        }
        app.distance = std::clamp(app.distance*std::exp(-io.MouseWheel*0.12f), 2.3f, 10.0f);
    }
    ImGui::EndChild(); ImGui::SameLine(0,14);
    ImGui::BeginChild("Controls", {panel_width, available.y-31}, true);
    ImGui::TextDisabled("PERFORMANCE");
    ImGui::SetWindowFontScale(1.8f);
    ImGui::Text("%.1f FPS", app.meter.fps());
    ImGui::SetWindowFontScale(1);
    ImGui::Text("Frame     %6.2f ms", app.meter.frame_ms());
    ImGui::Text("Render    %6.2f ms", app.render_stats.render_ms);
    if (app.render_stats.cpu_threads > 0) ImGui::TextDisabled("CPU render threads: %d", app.render_stats.cpu_threads);
    ImGui::TextDisabled("%d x %d  |  %d^3 volume", app.settings.width, app.settings.height, app.scene.volume.size());
    section("PLAYBACK");
    if (ImGui::Button(app.paused ? "Resume  [Space]" : "Pause   [Space]", {-1,0})) app.paused = !app.paused;
    ImGui::Checkbox("Orbit camera", &app.orbit);
    ImGui::Checkbox("Animate fog", &app.animate);
    if (ImGui::Button("Reset camera  [R]", {-1,0})) app.reset_camera();
    section("SCENE");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##preset", &app.preset, "Cloudy fog\0Uniform fog\0Empty / background\0")) app.regenerate();
    ImGui::TextDisabled("Fog extinction"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##extinction", &app.settings.extinction, 0, 8, "%.2f");
    ImGui::TextDisabled("Light intensity"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##light", &app.light_intensity, 1, 20, "%.1f");
    ImGui::TextDisabled("Exposure"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##exposure", &app.exposure, 0.3f, 3, "%.2f");
    section("QUALITY");
    ImGui::SetNextItemWidth(-1);
    ImGui::Combo("##quality", &app.quality, "320 x 180 / Fast\0 640 x 360 / Balanced\0 960 x 540 / Fine\0");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##volume", &app.volume, "64^3 density grid\0 128^3 density grid\0 256^3 density grid\0")) app.regenerate();
    ImGui::TextDisabled("Ray step (world units)"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##step", &app.settings.step_size, 0.0125f, 0.07f, "%.4f");
    section("EXPORT");
    if (ImGui::Button("Save PNG", {-1,0})) {
        try {
            const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const auto path = opts.output_dir/("fog-"+std::to_string(stamp)+".png");
            fog::write_png(app.image, path.string(), app.exposure);
            app.status = "Saved: " + path.string();
        } catch (const std::exception& e) { app.status = e.what(); }
        app.notice_until = glfwGetTime()+5;
    }
    ImGui::EndChild();
    ImGui::TextDisabled("Drag: orbit   Scroll: zoom   Space: pause   R: reset   Esc: close");
    if (!app.status.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", app.status.c_str());
    ImGui::End();
    if (glfwGetTime() < app.notice_until) {
        ImGui::SetNextWindowPos({viewport->WorkPos.x+30, viewport->WorkPos.y+80});
        ImGui::SetNextWindowBgAlpha(0.94f);
        ImGui::SetNextWindowSize({600,0});
        ImGui::Begin("Export notification", nullptr, ImGuiWindowFlags_NoDecoration |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs);
        ImGui::TextWrapped("%s", app.status.c_str());
        ImGui::End();
    }
    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) app.paused = !app.paused;
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) app.reset_camera();
    }
}

void write_stats(const Options& o, const App& app, const std::vector<Sample>& samples) {
    if (o.stats.empty()) return;
    const auto parent = std::filesystem::path(o.stats).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent);
    std::ofstream out(o.stats);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << std::setprecision(10) << "{\n  \"backend\": \"" << app.renderer->name()
        << "\", \"render_threads\": " << app.render_stats.cpu_threads << ",\n"
        << "  \"fps_definition\": \"rolling start-to-start frame period, including presentation and pacing\",\n"
        << "  \"frames\": [\n";
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        out << "    {\"render_ms\": " << s.render_ms << ", \"render_call_ms\": " << s.call_ms
            << ", \"frame_work_ms\": " << s.work_ms << ", \"simulation_time\": " << s.simulation_time
            << ", \"image_hash\": \"" << s.hash << "\"}" << (i+1 == samples.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
}

int run(const Options& opts, GLFWwindow* window) {
    App app(opts);
    fog::OpenGLPresenter presenter;
    std::vector<Sample> samples;
    auto previous = Clock::now();
    bool first = true;
    int frame = 0;
    while (!glfwWindowShouldClose(window)) {
        const auto start = Clock::now();
        const double period = std::chrono::duration<double>(start-previous).count();
        previous = start;
        if (!first) app.meter.record(period);
        glfwPollEvents();
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) break;
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
            glfwWaitEventsTimeout(0.05); first = true; continue;
        }
        app.tick(first ? 0 : std::min(period, 0.1));
        first = false;
        const auto render_start = Clock::now();
        app.render_stats = app.renderer->render(app.scene, app.settings, app.image);
        const double call_ms = std::chrono::duration<double, std::milli>(Clock::now()-render_start).count();
        presenter.upload(app.image, app.exposure);
        ImGui_ImplOpenGL2_NewFrame(); ImGui_ImplGlfw_NewFrame(); ImGui::NewFrame();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) glfwSetWindowShouldClose(window, GLFW_TRUE);
        draw_ui(app, presenter, opts);
        ImGui::Render();
        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0,0,width,height);
        glClearColor(0.045f,0.063f,0.086f,1); glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
        if (!opts.stats.empty()) {
            std::uint64_t hash = 14695981039346656037ull;
            for (unsigned char value : presenter.rgb8()) { hash ^= value; hash *= 1099511628211ull; }
            samples.push_back({app.render_stats.render_ms, call_ms,
                std::chrono::duration<double, std::milli>(Clock::now()-start).count(), app.time, hash});
        }
        ++frame;
        if (opts.frames && frame >= opts.frames) break;
    }
    if (!opts.capture.empty()) fog::write_png(app.image, opts.capture, app.exposure);
    write_stats(opts, app, samples);
    std::cout << "Viewer closed after " << frame << " frames. Backend: " << app.renderer->name()
              << ", CPU render threads: " << app.render_stats.cpu_threads << ".\n";
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "Fog Lab: shared OpenGL viewer for the Renderer API\n"
                      << "Options: --backend cpu --paused --frames N --capture PATH.png\n"
                      << "         --stats PATH.json --output-dir DIR\n";
            return 0;
        }
        const Options opts = options(argc, argv);
        // Reject unavailable backends before creating a window.
        fog::make_renderer(opts.backend);
        glfwSetErrorCallback([](int code, const char* text) { std::cerr << "GLFW " << code << ": " << text << '\n'; });
        if (!glfwInit()) throw std::runtime_error("Cannot initialize GLFW. A desktop display is required.");
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2); glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
        const std::string title = "Fog Lab | " + opts.backend;
        GLFWwindow* window = glfwCreateWindow(1160,820,title.c_str(),nullptr,nullptr);
        if (!window) { glfwTerminate(); throw std::runtime_error("Cannot create an OpenGL window."); }
        glfwSetWindowSizeLimits(window,960,720,GLFW_DONT_CARE,GLFW_DONT_CARE);
        glfwMakeContextCurrent(window); glfwSwapInterval(1);
        IMGUI_CHECKVERSION(); ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr; io.FontGlobalScale = 1.15f;
        theme();
        ImGui_ImplGlfw_InitForOpenGL(window,true); ImGui_ImplOpenGL2_Init();
        int result;
        try { result = run(opts,window); }
        catch (const std::exception& e) { std::cerr << "Viewer error: " << e.what() << '\n'; result = 1; }
        ImGui_ImplOpenGL2_Shutdown(); ImGui_ImplGlfw_Shutdown(); ImGui::DestroyContext();
        glfwDestroyWindow(window); glfwTerminate();
        return result;
    } catch (const std::exception& e) { std::cerr << "Error: " << e.what() << '\n'; return 1; }
}
