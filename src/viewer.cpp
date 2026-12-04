#include "fog/build_info.hpp"
#include "fog/frame_meter.hpp"
#include "backend_cli.hpp"
#include "opengl_presenter.hpp"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl2.h"
#include <GLFW/glfw3.h>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using Clock = std::chrono::steady_clock;
const char* const scene_names[] = {"layered","fog","uniform","empty"};
struct Options {
    fog::BackendOptions backend_options;
    std::string backend = "cpu", capture, stats;
    std::string workload = "comparison";
    std::filesystem::path output_dir;
    int frames = 0;
    int size = 0; // square render resolution in pixels; 0 keeps the workload's size
    bool paused = false;
    bool record = false; // screen-recording layout: image only, FPS and render time in the corner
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
        if (key == "--record") { o.record = true; continue; }
        if (i+1 == argc) throw std::invalid_argument("Missing value for " + key);
        const std::string value = argv[++i];
        if (fog::cli::parse_backend_option(o.backend_options, key, value)) continue;
        if (key == "--backend") o.backend = value;
        else if (key == "--workload") o.workload = value;
        else if (key == "--capture") o.capture = value;
        else if (key == "--stats") o.stats = value;
        else if (key == "--output-dir") o.output_dir = value;
        else if (key == "--frames") {
            o.frames = fog::cli::integer(value);
            if (o.frames < 1) throw std::invalid_argument("Frames must be a positive integer.");
        } else if (key == "--size") {
            o.size = fog::cli::integer(value);
            if (o.size < 160 || o.size > 3840) throw std::invalid_argument("Size must be between 160 and 3840 pixels.");
        } else throw std::invalid_argument("Unknown option: " + key);
    }
    if (o.workload != "comparison" && o.workload != "preview")
        throw std::invalid_argument("Workload must be comparison or preview.");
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

struct Sample {
    std::string backend;
    fog::RenderStats render;
    double call_ms = 0, work_ms = 0, simulation_time = 0;
    double frame_period_ms = 0, viewer_fps = 0;
    int width = 0, height = 0, volume_size = 0;
    float step_size = 0, fog_size = 1;
    const char* scene_name = "layered";
    std::uint64_t hash = 0;
};

struct App {
    App(const Options& o, std::unique_ptr<fog::Renderer> initial)
        : renderer(std::move(initial)), paused(o.paused), record_mode(o.record) {
        apply_workload(o.workload == "comparison" ? 1 : 0);
        if (o.size > 0 && o.size != width) {
            width = o.size;
            workload = 2; // Custom
        }
    }
    fog::Scene scene = fog::make_scene(64, "layered");
    fog::Bounds base_bounds = scene.bounds;
    fog::RenderSettings settings;
    std::unique_ptr<fog::Renderer> renderer;
    const std::vector<fog::BackendInfo> backends = fog::renderer_backends();
    const char* pending_backend = nullptr;
    fog::Image image;
    fog::FrameMeter meter;
    fog::RenderStats render_stats;
    float yaw = 0.753f, pitch = 0.309f, distance = 6.8f, exposure = 1.3f;
    float light_intensity = 11.0f;
    float fog_size = 1;
    double time = 0;
    bool paused = false, orbit = true, animate = true;
    bool record_mode = false;
    int width = 720, volume_size = 64, preset = 0, workload = 1;
    std::string status = "Drag the scene to look around.";
    double notice_until = 0;
    void reset_camera() {
        yaw = 0.753f; pitch = 0.309f; distance = preset == 0 ? 6.8f : 4.6f;
        scene.camera.target = preset == 0 ? fog::Vec3{0,0.45f,0} : fog::Vec3{};
    }
    void regenerate() {
        scene.volume = fog::make_volume(volume_size, scene_names[preset]);
    }
    void select_scene() {
        scene = fog::make_scene(volume_size, scene_names[preset]);
        base_bounds = scene.bounds;
        fog_size = 1;
        reset_camera();
    }
    void apply_workload(int selection) {
        workload = selection;
        if (selection == 2) return;
        preset = 0;
        width = selection == 1 ? 720 : 360;
        volume_size = selection == 1 ? 256 : 64;
        settings.step_size = selection == 1 ? 0.0125f : 0.05f;
        settings.extinction = 3;
        time = 0;
        select_scene();
    }
    void tick(double dt) {
        if (!paused) {
            time += dt;
            if (orbit) yaw += static_cast<float>(dt)*0.18f;
        }
        scene.camera.origin = scene.camera.target + fog::Vec3{distance*std::cos(pitch)*std::sin(yaw), distance*std::sin(pitch),
                               distance*std::cos(pitch)*std::cos(yaw)};
        scene.bounds.lower = {base_bounds.lower.x*fog_size, base_bounds.lower.y, base_bounds.lower.z*fog_size};
        scene.bounds.upper = {base_bounds.upper.x*fog_size,
            base_bounds.lower.y+(base_bounds.upper.y-base_bounds.lower.y)*fog_size, base_bounds.upper.z*fog_size};
        scene.density_offset = animate ? fog::Vec3{0.14f*static_cast<float>(std::sin(time*0.75)),
            0.08f*static_cast<float>(std::sin(time*0.53)), 0.12f*static_cast<float>(std::sin(time*0.63))} : fog::Vec3{};
        scene.light_radiance = {light_intensity, light_intensity*0.97f, light_intensity*0.90f};
        scene.ground = false;
        scene.solid_background = true;
        scene.background_color = {0.02f, 0.02f, 0.03f};
        settings.width = width; settings.height = width;
    }
};

void section(const char* title) {
    ImGui::Spacing(); ImGui::TextDisabled("%s", title); ImGui::Separator();
}

// ImGui draw callbacks that run on the render thread right before and after the image is drawn.
void begin_display_callback(const ImDrawList*, const ImDrawCmd* command) {
    static_cast<const fog::OpenGLPresenter*>(command->UserCallbackData)->begin_display();
}
void end_display_callback(const ImDrawList*, const ImDrawCmd* command) {
    static_cast<const fog::OpenGLPresenter*>(command->UserCallbackData)->end_display();
}

// Draw the scene image as an ImGui item. The presenter's shader converts the float image
// to display colors on the GPU, only for this one draw.
void draw_scene_image(fog::OpenGLPresenter& presenter, ImVec2 size) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddCallback(begin_display_callback, &presenter);
    ImGui::Image(static_cast<ImTextureID>(presenter.texture()), size);
    draw->AddCallback(end_display_callback, &presenter);
}

// Draw text lines, right-aligned, in a dark box at the top-right corner of the last
// ImGui item (the scene image). The first line is drawn in the accent color.
void draw_corner_text(const char* const lines[], const float sizes[], int count) {
    ImFont* font = ImGui::GetFont();
    float box_width = 0, box_height = 0;
    for (int i = 0; i < count; ++i) {
        const ImVec2 t = font->CalcTextSizeA(sizes[i], 1.0e30f, 0, lines[i]);
        if (t.x > box_width) box_width = t.x;
        box_height += t.y + 2;
    }
    const ImVec2 corner = ImGui::GetItemRectMax();
    const ImVec2 top_left = {corner.x-box_width-18, ImGui::GetItemRectMin().y+8};
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({top_left.x-6, top_left.y-3}, {top_left.x+box_width+6, top_left.y+box_height+3},
                        IM_COL32(0,0,0,150), 4);
    float y = top_left.y;
    for (int i = 0; i < count; ++i) {
        const ImVec2 t = font->CalcTextSizeA(sizes[i], 1.0e30f, 0, lines[i]);
        ImU32 color = IM_COL32(210,215,220,255);
        if (i == 0) color = IM_COL32(110,240,200,255);
        draw->AddText(font, sizes[i], {top_left.x+box_width-t.x, y}, color, lines[i]);
        y += t.y + 2;
    }
}

// Draw the backend name in upper case, in a dark box at the top-left corner of the last
// ImGui item (the scene image).
void draw_backend_label(const char* backend, float size) {
    std::string label = backend;
    for (char& letter : label) {
        letter = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));
    }
    ImFont* font = ImGui::GetFont();
    const ImVec2 text_size = font->CalcTextSizeA(size, 1.0e30f, 0, label.c_str());
    const ImVec2 corner = ImGui::GetItemRectMin();
    const ImVec2 top_left = {corner.x+18, corner.y+8};
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({top_left.x-6, top_left.y-3}, {top_left.x+text_size.x+6, top_left.y+text_size.y+3},
                        IM_COL32(0,0,0,150), 4);
    draw->AddText(font, size, top_left, IM_COL32(255,255,255,255), label.c_str());
}

// Left drag over the image orbits the camera, the mouse wheel zooms.
// Call it right after ImGui::Image so that "hovered" means the image.
void handle_camera_input(App& app) {
    if (!ImGui::IsItemHovered()) return;
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
        app.yaw -= io.MouseDelta.x*0.008f;
        app.pitch = std::clamp(app.pitch+io.MouseDelta.y*0.006f, -0.1f, 1.3f);
        app.orbit = false;
    }
    app.distance = std::clamp(app.distance*std::exp(-io.MouseWheel*0.12f), 1.2f, 14.0f);
}

// Recording layout: only the scene image on black, the backend name in the top-left corner,
// and FPS and render time in the top-right corner.
void draw_record_view(App& app, fog::OpenGLPresenter& presenter) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0,0});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0,0,0,255));
    ImGui::Begin("Fog Lab recording", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    // Largest square that fits, centered in the window.
    const ImVec2 region = ImGui::GetContentRegionAvail();
    const float side = std::min(region.x, region.y);
    ImGui::SetCursorPos({(region.x-side)*0.5f, (region.y-side)*0.5f});
    draw_scene_image(presenter, {side, side});
    handle_camera_input(app);
    char fps_line[32];
    char time_line[48];
    std::snprintf(fps_line, sizeof(fps_line), "%.1f FPS", app.meter.fps());
    std::snprintf(time_line, sizeof(time_line), "Render %.2f ms", app.render_stats.render_ms);
    const char* lines[2] = {fps_line, time_line};
    const float sizes[2] = {ImGui::GetFontSize()*2.2f, ImGui::GetFontSize()*1.4f};
    draw_corner_text(lines, sizes, 2);
    draw_backend_label(app.renderer->name(), ImGui::GetFontSize()*2.2f);
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// Keyboard shortcuts shared by both layouts.
void handle_keys(App& app) {
    if (ImGui::GetIO().WantTextInput) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) app.paused = !app.paused;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) app.reset_camera();
    if (ImGui::IsKeyPressed(ImGuiKey_H, false)) app.record_mode = !app.record_mode;
    // 1, 2, 3 switch to the first, second, third backend (cpu, openmp, cuda) when it is available.
    const ImGuiKey number_keys[3] = {ImGuiKey_1, ImGuiKey_2, ImGuiKey_3};
    for (int i = 0; i < 3 && i < static_cast<int>(app.backends.size()); ++i) {
        if (!ImGui::IsKeyPressed(number_keys[i], false)) continue;
        const fog::BackendInfo& backend = app.backends[i];
        if (!backend.unavailable_reason.empty()) {
            app.status = std::string(backend.name) + " is unavailable: " + backend.unavailable_reason;
            app.notice_until = glfwGetTime()+5;
        } else if (std::string(app.renderer->name()) != backend.name) {
            app.pending_backend = backend.name;
        }
    }
}

// A short message box, for example after Save PNG or a failed backend switch.
void draw_notice(App& app) {
    if (glfwGetTime() >= app.notice_until) return;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({viewport->WorkPos.x+30, viewport->WorkPos.y+80});
    ImGui::SetNextWindowBgAlpha(0.94f);
    ImGui::SetNextWindowSize({600,0});
    ImGui::Begin("Status notification", nullptr, ImGuiWindowFlags_NoDecoration |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs);
    ImGui::TextWrapped("%s", app.status.c_str());
    ImGui::End();
}

void draw_controls_view(App& app, fog::OpenGLPresenter& presenter, const Options& opts) {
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
    const float w = std::min(region.x, region.y), h = w;
    const ImVec2 start = ImGui::GetCursorPos();
    ImGui::SetCursorPos({start.x+(region.x-w)*0.5f, start.y+(region.y-h)*0.5f});
    draw_scene_image(presenter, {w,h});
    handle_camera_input(app);
    {
        // FPS, voxel count and pixel count in the top-right corner of the image.
        const long long n = app.scene.volume.size();
        char lines[3][48];
        std::snprintf(lines[0], sizeof(lines[0]), "%.1f FPS", app.meter.fps());
        std::snprintf(lines[1], sizeof(lines[1]), "%lld voxels (%lld^3)", n*n*n, n);
        std::snprintf(lines[2], sizeof(lines[2]), "%lld pixels (%d x %d)",
                      static_cast<long long>(app.settings.width)*app.settings.height,
                      app.settings.width, app.settings.height);
        const char* text[3] = {lines[0], lines[1], lines[2]};
        const float sizes[3] = {ImGui::GetFontSize()*1.6f, ImGui::GetFontSize(), ImGui::GetFontSize()};
        draw_corner_text(text, sizes, 3);
    }
    ImGui::EndChild(); ImGui::SameLine(0,14);
    ImGui::BeginChild("Controls", {panel_width, available.y-31}, true);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##backend", app.renderer->name())) {
        for (const auto& backend : app.backends) {
            ImGui::BeginDisabled(!backend.unavailable_reason.empty());
            const bool selected = std::string(app.renderer->name()) == backend.name;
            if (ImGui::Selectable(backend.name, selected) && !selected) app.pending_backend = backend.name;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !backend.unavailable_reason.empty())
                ImGui::SetTooltip("%s", backend.unavailable_reason.c_str());
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("PERFORMANCE");
    ImGui::SetWindowFontScale(1.8f);
    ImGui::Text("%.1f FPS", app.meter.fps());
    ImGui::SetWindowFontScale(1);
    ImGui::Text("Frame     %6.2f ms", app.meter.frame_ms());
    ImGui::Text("Render    %6.2f ms", app.render_stats.render_ms);
    if (app.render_stats.kernel_ms) ImGui::TextDisabled("CUDA kernel: %.2f ms", *app.render_stats.kernel_ms);
    if (app.render_stats.cpu_threads > 0) ImGui::TextDisabled("CPU render threads: %d", app.render_stats.cpu_threads);
    ImGui::TextDisabled("%d x %d  |  %d^3 volume", app.settings.width, app.settings.height, app.scene.volume.size());
    ImGui::TextDisabled("%s workload", app.workload == 0 ? "Preview" : app.workload == 1 ? "Comparison" : "Custom");
    section("PLAYBACK");
    if (ImGui::Button(app.paused ? "Resume  [Space]" : "Pause   [Space]", {-1,0})) app.paused = !app.paused;
    ImGui::Checkbox("Orbit camera", &app.orbit);
    ImGui::Checkbox("Animate fog", &app.animate);
    if (ImGui::Button("Reset camera  [R]", {-1,0})) app.reset_camera();
    section("SCENE");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##preset", &app.preset, "Layered fog / Large\0Cloudy fog / Original\0Uniform fog\0Empty / background\0")) {
        app.select_scene(); app.workload = 2;
    }
    ImGui::TextDisabled("Fog size"); ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##fog-size", &app.fog_size, 0.7f, 3.0f, "%.2fx")) app.workload = 2;
    ImGui::TextDisabled("Fog extinction"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##extinction", &app.settings.extinction, 0, 8, "%.2f");
    ImGui::TextDisabled("Light intensity"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##light", &app.light_intensity, 1, 20, "%.1f");
    ImGui::TextDisabled("Exposure"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##exposure", &app.exposure, 0.3f, 3, "%.2f");
    section("QUALITY");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##workload", &app.workload, "Preview / Fast\0Comparison / CPU load\0Custom\0")) app.apply_workload(app.workload);
    ImGui::SetNextItemWidth(-1);
    ImGui::TextDisabled("Image size (square, px)"); ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##width", &app.width, 160, 3840, "%d px")) {
        app.width = (app.width/16)*16;
        if (app.width < 160) app.width = 160;
        app.workload = 2;
    }
    ImGui::TextDisabled("Density grid size (N^3)"); ImGui::SetNextItemWidth(-1);
    ImGui::SliderInt("##volume", &app.volume_size, 16, 512, "%d^3");
    if (ImGui::IsItemDeactivatedAfterEdit()) { app.regenerate(); app.workload = 2; }
    ImGui::TextDisabled("Ray step (world units)"); ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##step", &app.settings.step_size, 0.005f, 0.07f, "%.4f")) app.workload = 2;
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
    ImGui::TextDisabled("Drag: orbit   Scroll: zoom   Space: pause   R: reset   H: recording view   Esc: close");
    if (!app.status.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", app.status.c_str());
    ImGui::End();
}

// In the recording view the window cannot be resized: its inner area is locked to the
// render resolution, so one image pixel is one screen pixel. The full layout is resizable.
void update_window_mode(GLFWwindow* window, const App& app, bool& was_record) {
    if (app.record_mode) {
        if (!was_record) {
            glfwSetWindowSizeLimits(window, GLFW_DONT_CARE, GLFW_DONT_CARE, GLFW_DONT_CARE, GLFW_DONT_CARE);
            glfwSetWindowAttrib(window, GLFW_RESIZABLE, GLFW_FALSE);
        }
        int width, height;
        glfwGetWindowSize(window, &width, &height);
        if (width != app.width || height != app.width) glfwSetWindowSize(window, app.width, app.width);
    } else if (was_record) {
        glfwSetWindowAttrib(window, GLFW_RESIZABLE, GLFW_TRUE);
        glfwSetWindowSize(window, 1160, 820);
        glfwSetWindowSizeLimits(window, 960, 720, GLFW_DONT_CARE, GLFW_DONT_CARE);
    }
    was_record = app.record_mode;
}

void draw_ui(App& app, fog::OpenGLPresenter& presenter, const Options& opts) {
    if (app.record_mode) {
        draw_record_view(app, presenter);
    } else {
        draw_controls_view(app, presenter, opts);
    }
    draw_notice(app);
    handle_keys(app);
}

void write_stats(const Options& o, const std::vector<Sample>& samples) {
    if (o.stats.empty()) return;
    const auto parent = std::filesystem::path(o.stats).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent);
    std::ofstream out(o.stats);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    const std::string last_backend = samples.empty() ? o.backend : samples.back().backend;
    const int last_threads = samples.empty() ? 0 : samples.back().render.cpu_threads;
    out << std::setprecision(10) << "{\n  \"backend\": " << std::quoted(last_backend)
        << ", \"render_threads\": " << last_threads << ",\n"
        << "  \"initial_backend\": " << std::quoted(o.backend) << ",\n"
        << "  \"model_version\": " << std::quoted(fog::model_version) << ",\n"
        << "  \"initial_workload\": " << std::quoted(o.workload) << ",\n"
        << "  \"fps_definition\": \"rolling start-to-start frame period, including presentation and pacing\",\n"
        << "  \"frames\": [\n";
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        out << "    {\"backend\": " << std::quoted(s.backend)
            << ", \"cpu_threads\": " << s.render.cpu_threads
            << ", \"render_ms\": " << s.render.render_ms << ", \"render_call_ms\": " << s.call_ms
            << ", \"frame_work_ms\": " << s.work_ms << ", \"simulation_time\": " << s.simulation_time
            << ", \"frame_period_ms\": " << s.frame_period_ms << ", \"viewer_fps\": " << s.viewer_fps
            << ", \"width\": " << s.width << ", \"height\": " << s.height
            << ", \"volume_size\": " << s.volume_size << ", \"step_size\": " << s.step_size
            << ", \"fog_size\": " << s.fog_size << ", \"scene\": \"" << s.scene_name << "\""
            << ", \"image_hash\": \"" << s.hash << '\"';
        if (s.backend == "cuda") {
            out << ", \"block_x\": " << o.backend_options.block_x << ", \"block_y\": " << o.backend_options.block_y
                << ", \"density_access\": " << std::quoted(fog::cli::density_access_name(o.backend_options.density_access));
        }
        fog::cli::write_device_timings(out, s.render);
        out << '}' << (i+1 == samples.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
}

int run(const Options& opts, GLFWwindow* window, std::unique_ptr<fog::Renderer> initial) {
    App app(opts, std::move(initial));
    fog::OpenGLPresenter presenter;
    std::vector<Sample> samples;
    auto previous = Clock::now();
    bool first = true;
    bool was_record = false;
    int frame = 0;
    while (!glfwWindowShouldClose(window)) {
        update_window_mode(window, app, was_record);
        if (app.pending_backend) {
            try {
                app.renderer = fog::make_renderer(app.pending_backend, opts.backend_options);
                const std::string title = std::string("Fog Lab | ") + app.renderer->name();
                glfwSetWindowTitle(window, title.c_str());
                app.meter = fog::FrameMeter{};
                first = true;
            } catch (const std::exception& e) {
                app.status = e.what();
                app.notice_until = glfwGetTime()+5;
            }
            app.pending_backend = nullptr;
        }
        const auto start = Clock::now();
        const double period = std::chrono::duration<double>(start-previous).count();
        const double measured_period_ms = first ? 0 : period*1000;
        previous = start;
        if (!first) app.meter.record(period);
        glfwPollEvents();
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) break;
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
            glfwWaitEventsTimeout(0.05); first = true; continue;
        }
        app.tick(first ? 0 : std::min(period, 0.5));
        first = false;
        const auto render_start = Clock::now();
        app.render_stats = app.renderer->render(app.scene, app.settings, app.image);
        const double call_ms = std::chrono::duration<double, std::milli>(Clock::now()-render_start).count();
        Sample sample;
        if (!opts.stats.empty()) sample.backend = app.renderer->name();
        sample.render = app.render_stats; sample.call_ms = call_ms; sample.simulation_time = app.time;
        sample.frame_period_ms = measured_period_ms; sample.viewer_fps = app.meter.fps();
        sample.width = app.image.width; sample.height = app.image.height; sample.volume_size = app.scene.volume.size();
        sample.step_size = app.settings.step_size; sample.fog_size = app.fog_size; sample.scene_name = scene_names[app.preset];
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
            sample.work_ms = std::chrono::duration<double, std::milli>(Clock::now()-start).count();
            // FNV-1a style hash of the rendered float pixels, only when --stats asks for it.
            // It reads each float's 32 bits at once, which is 4 times faster than byte by byte.
            std::uint64_t hash = 14695981039346656037ull;
            for (const fog::Vec3& pixel : app.image.pixels) {
                const float channels[3] = {pixel.x, pixel.y, pixel.z};
                for (float channel : channels) {
                    std::uint32_t bits;
                    std::memcpy(&bits, &channel, sizeof(bits));
                    hash ^= bits;
                    hash *= 1099511628211ull;
                }
            }
            sample.hash = hash;
            samples.push_back(sample);
        }
        ++frame;
        if (opts.frames && frame >= opts.frames) break;
    }
    if (!opts.capture.empty()) fog::write_png(app.image, opts.capture, app.exposure);
    write_stats(opts, samples);
    std::cout << "Viewer closed after " << frame << " frames. Backend: " << app.renderer->name()
              << ".\n";
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "Fog Lab: shared OpenGL viewer for the Renderer API\n"
                      << "Options: --paused --record --frames N --capture PATH.png\n"
                      << "         --size N (square render resolution, 160-3840 px; default from workload)\n"
                      << "         --record starts in the recording view: image only, with FPS and\n"
                      << "         render time in the corner (press H to switch views). The window\n"
                      << "         is locked to the render resolution and cannot be resized.\n"
                      << "         --stats PATH.json --output-dir DIR\n"
                      << "         --workload comparison|preview (default comparison)\n";
            fog::cli::print_backend_help(std::cout);
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--list-backends") {
            fog::cli::list_backends(std::cout);
            return 0;
        }
        const Options opts = options(argc, argv);
        // Reject unavailable backends before creating a window.
        auto renderer = fog::make_renderer(opts.backend, opts.backend_options);
        glfwSetErrorCallback([](int code, const char* text) { std::cerr << "GLFW " << code << ": " << text << '\n'; });
        if (!glfwInit()) throw std::runtime_error("Cannot initialize GLFW. A desktop display is required.");
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2); glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
        const std::string title = "Fog Lab | " + opts.backend;
        // With --record, the first frame resizes the window to the render resolution.
        GLFWwindow* window = glfwCreateWindow(1160,820,title.c_str(),nullptr,nullptr);
        if (!window) { glfwTerminate(); throw std::runtime_error("Cannot create an OpenGL window."); }
        if (!opts.record) glfwSetWindowSizeLimits(window,960,720,GLFW_DONT_CARE,GLFW_DONT_CARE);
        glfwMakeContextCurrent(window); glfwSwapInterval(1);
        IMGUI_CHECKVERSION(); ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr; io.FontGlobalScale = 1.15f;
        theme();
        ImGui_ImplGlfw_InitForOpenGL(window,true); ImGui_ImplOpenGL2_Init();
        int result;
        try { result = run(opts,window,std::move(renderer)); }
        catch (const std::exception& e) { std::cerr << "Viewer error: " << e.what() << '\n'; result = 1; }
        ImGui_ImplOpenGL2_Shutdown(); ImGui_ImplGlfw_Shutdown(); ImGui::DestroyContext();
        glfwDestroyWindow(window); glfwTerminate();
        return result;
    } catch (const std::exception& e) { std::cerr << "Error: " << e.what() << '\n'; return 1; }
}
