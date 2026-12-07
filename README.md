# Fog Lab: Interactive CPU Volumetric Fog App

A small C++17 reference renderer for the [ECE 759 project proposal](https://docs.google.com/document/d/1c7Nj0IjxS6G_OWNE14HIIFzhGo17rmg2iL9wVTeFJP4/edit).
The app renders animated volumetric fog on **one CPU thread**, with an interactive OpenGL window, camera controls, and a live FPS panel. It uses one shared presentation and timing layer for the current CPU backend and future GPU backends.

## Set up and run the desktop viewer

### 1. Install system tools

**macOS.** Install the Apple Command Line Tools, then check that Git, Python 3, and the C++ compiler are available. If `python3` is missing, install Python 3 from Python.org. [Apple Command Line Tools](https://developer.apple.com/documentation/xcode/installing-the-command-line-tools) · [Python downloads](https://www.python.org/downloads/)

```sh
xcode-select --install
```

After the installer finishes, run `git --version`, `python3 --version`, and `c++ --version`.

**Windows.** Install Git and Python 3. In the Visual Studio Build Tools 2022 installer, select **Desktop development with C++** and keep the MSVC v143 compiler and a Windows SDK selected. Open a fresh PowerShell and run `git --version` and `python --version`. [Git for Windows](https://git-scm.com/install/windows) · [Python for Windows](https://www.python.org/downloads/windows/) · [Visual Studio 2022 downloads](https://learn.microsoft.com/en-us/visualstudio/releases/2022/release-history) · [Microsoft C++ workload](https://learn.microsoft.com/en-us/visualstudio/install/workload-component-id-vs-build-tools?view=vs-2022#desktop-development-with-c)

**Ubuntu desktop.** Install the compiler, Python virtual environment support, and development packages for OpenGL and both GLFW window backends. Launch the viewer from a graphical desktop session. [GLFW build dependencies](https://www.glfw.org/docs/3.4/compile_guide.html#compile_deps) · [Ubuntu OpenGL development package](https://packages.ubuntu.com/noble/libgl1-mesa-dev)

```sh
sudo apt update
sudo apt install git build-essential python3 python3-venv pkg-config \
  libgl1-mesa-dev xorg-dev libwayland-dev libxkbcommon-dev
```

### 2. Clone and launch

```sh
git clone https://github.com/willy229liu/ECE759-Project.git
cd ECE759-Project
```

```sh
# macOS / Linux
python3 scripts/run_viewer.py
```

```powershell
# Windows
python scripts/run_viewer.py
```

The launcher builds the viewer in `build-app` and opens the window. It uses CMake 3.24 or newer. If CMake is missing, it creates `.venv-build` and installs the CMake and Ninja versions pinned in `requirements-build.txt`. If `cmake --version` reports an older system version, upgrade that installation before launching.

The first launch fetches the pinned GLFW and Dear ImGui sources from GitHub and may fetch build tools from PyPI. Subsequent launches reuse the local dependencies and build. [Dependency versions and licenses](THIRD_PARTY.md)

### 3. Check the installation

The viewer should open a fog scene with a live FPS panel. For a short smoke check that exits automatically, run the following command with `python3` on macOS or Linux and `python` on Windows.

```sh
python3 scripts/run_viewer.py --workload preview --frames 3 --capture outputs/setup-smoke.png --stats outputs/setup-smoke.json
```

Check that `outputs/setup-smoke.png` contains the rendered scene and `outputs/setup-smoke.json` records three frames. The clean setup check was run on macOS. The viewer was also run on Windows with an RTX 5080 Laptop GPU. Linux desktop execution was not tested. For terminal-only rendering or Euler, follow the [headless CPU setup](#headless-cpu-reference).

### Workloads

Normal startup now selects **Comparison**: larger layered fog with enough sampling work to make the single-thread CPU renderer visibly slow. The same command still opens the app:

```sh
python3 scripts/run_viewer.py
```

| Workload | Image | Density grid | Ray step |
| --- | --- | --- | --- |
| Comparison (default) | 720 x 720 | 256^3 | 0.0125 |
| Preview | 360 x 360 | 64^3 | 0.05 |

Formal CPU/OpenMP/CUDA comparisons run headlessly on Euler at square image resolutions of **720 x 720** and **1440 x 1440**, with the same scene, camera, density grid, and step size within each comparison. A 1440 x 1440 image contains four times as many pixels as a 720 x 720 image. The interactive presentation uses **720 x 720** with the shared OpenGL display and FPS panel.

The layered scene contains eight overlapping cloud plumes and three wavy fog bands. Its bounding volume spans `4 x 3.2 x 4` world units, compared with `2 x 2 x 2` for the original scene. The **Fog size** slider can expand it further. The lighting model remains the existing simple directional source.

Select Preview under **Quality**, or launch with `python3 scripts/run_viewer.py --workload preview` for faster interaction. Changing the resolution, density grid, step, scene, or fog size selects Custom settings.

On the local Apple M5 on November 15, 2026, the earlier 640 x 360 default animated app measured a median of **4.7 displayed FPS** and **204 ms** of CPU render time after discarding the first two of twelve frames. The timings vary with hardware, view, and settings. The heavier workload increases actual ray-marching work, with no added delay or 10-FPS cap. Future CPU/GPU comparisons must hold the scene, camera, animation state, grid, resolution, and step fixed. See `docs/cpu_workload.md` for measurement details.

### Controls

| Control | Action |
| --- | --- |
| Backend selector | Switch among available renderers while keeping the scene and camera |
| Left drag over image | Orbit the camera; disables automatic orbit |
| Mouse wheel over image | Zoom |
| Space / Pause | Pause or resume fog animation and automatic orbit |
| R / Reset camera | Restore the starting camera |
| Orbit camera / Animate fog | Toggle camera motion and density deformation independently |
| Scene, extinction, light, exposure | Change the scene and appearance live |
| Fog size | Expand or shrink the fog bounds while keeping the bottom fixed |
| Quality controls | Switch Comparison/Preview, or change the square image size (160-3840 px), density grid size (16-512), and ray step |
| Save PNG | Save the rendered image under `Pictures/FogLab` in the user directory |
| H | Switch between the full layout and the recording view |
| 1 / 2 / 3 | Switch to the cpu / openmp / cuda backend, when it is built |
| Esc | Close the app |

**Recording view.** For screen recordings, start with `--record` (or press **H**). The window then shows only the scene image, with the backend name in large letters in the top-left corner and FPS and render time in the top-right corner. The window cannot be resized or maximized: its inner area is locked to the render resolution, so one image pixel is one screen pixel. Pressing **H** again returns to the resizable full layout. Mouse orbit and zoom, Space, R, and the 1 / 2 / 3 backend keys still work.

The render resolution comes from the workload (720 x 720 for Comparison, 360 x 360 for Preview). Use `--size N` to choose another square resolution from 160 to 3840 pixels:

```sh
python3 scripts/run_viewer.py --build-openmp --build-cuda --record --backend cuda --size 1024
```

The controls panel scrolls on smaller windows. The fog animation deforms sampling positions in a **precomputed density field**; it is a visual animation, not a fluid simulation. Pausing freezes the scene while the rendering and display loop continues.

### Shared display and FPS

```text
cpu    ──┐
openmp ──┼── Image (linear RGB) ── OpenGLPresenter ── shared window and controls
cuda   ──┘                                  │
                                       shared FrameMeter
```

`src/opengl_presenter.cpp` owns the OpenGL texture and common display transform. It uploads the linear float image as it is, and a small fragment shader applies the exposure tone mapping and gamma 2.2 on the GPU while the image is drawn, so the CPU does no per-pixel display work. On an RTX 5080 Laptop GPU at 720 x 720 this cut the non-render time per frame from about 18 ms (CPU conversion) to about 1.3 ms. The shader uses the same formula as `display_rgb8`, which PNG/PPM export still uses on the CPU; the two agree to within one 8-bit step. `include/fog/frame_meter.hpp` measures rolling frame periods. Neither component selects a rendering backend. `src/viewer.cpp` calls the chosen `Renderer` through the common API and composes the shared UI.

The top-right corner of the image shows FPS, the voxel count (N^3), and the pixel count. There are no mesh vertices in this renderer. **FPS** uses a rolling average of start-to-start frame periods, including rendering, upload, GPU display conversion, UI work, presentation, and pacing. With vsync on, FPS cannot go above the display's refresh rate. **Frame** is the corresponding average frame period. **Render** shows backend work, with separate CUDA event timing when supplied. Switching backends resets the rolling FPS window, and frame captures identify the backend that produced each image.

The serial CPU and OpenMP backends are ready; [docs/openmp.md](docs/openmp.md) has the OpenMP correctness checks and thread scaling. The CUDA extension file is wired into an optional build with the same display, FPS, and headless paths. Use `--list-backends` to see build and runtime availability. See the [team handoff](docs/team_handoff.md) for optional build flags and ownership.

For app smoke checks with a desktop display:

```sh
python3 scripts/run_viewer.py --frames 20 --capture outputs/live.png --stats outputs/live.json
python3 scripts/run_viewer.py --paused --frames 6 --stats outputs/paused.json
```

Animated frames were checked to differ, paused frames to match, and the live pause/resume controls and FPS panel were inspected on macOS. An opt-in desktop smoke test is available as `python3 tests/test_viewer.py <path-to-viewer-executable>`. Headless numerical tests remain independent of the desktop app.

## Headless CPU reference

On macOS and Linux, use a C++17 compiler and Make to build the headless renderer. The Apple Command Line Tools or Ubuntu's `build-essential` supply these tools. Python 3 runs the helper scripts and CLI tests with its standard library. This build uses the C++ standard library and works in a terminal session.

Run from the project root:

```sh
make
./build/fog_render
./build/fog_render --output outputs/fog.png
```

Open `outputs/fog.png` to see the result. The default scene contains a bounded fog volume above a checkerboard floor. Headless rendering works without a display server.

```sh
# Small preview
./build/fog_render --width 360 --height 360 --volume-size 64 \
  --step-size 0.04 --output outputs/preview.ppm

# CPU reference with the proposal's 256^3 volume
./build/fog_render --backend cpu --width 720 --height 720 \
  --volume-size 256 --step-size 0.025 \
  --output outputs/reference.ppm --linear-output outputs/reference.pfm \
  --metrics outputs/reference.json

# Change the fog density or camera
./build/fog_render --density 1.5 --camera front --output outputs/front.ppm

# Background comparison
./build/fog_render --scene empty --output outputs/empty.ppm

# List all controls
./build/fog_render --help
```

The default build enables the serial renderer. An unavailable backend request fails with a reason. Use `--list-backends` to see the available choices.

### Run on Euler

From the repository root on Euler, check `c++ --version` and `make --version`. Load a compiler module that supports C++17 if needed. The job scripts already set `--partition=instruction` and try `module load gcc`. Change the partition if your allocation differs. Euler has no display, so it uses the headless `fog_render`, not the viewer. The job renders a square 720 x 720 image of the layered cloud with no floor and a dark solid background, and writes a PNG.

```sh
sbatch slurm/cpu_reference.sbatch
```

The job uses a build directory keyed by Slurm job ID and writes the PNG image, linear RGB reference, and timing JSON under `outputs/`. See the [team handoff](docs/team_handoff.md#integration-and-benchmarking-owner) for the shared benchmark job and options. The serial CPU path passed Euler build, numerical, and export tests in Slurm job 124975 on November 20, 2026. In a separate same-allocation resolution pilot (job 124977, AMD EPYC 9254, GCC 14.3.1, one CPU), the median render times were 1.698 seconds at 720 x 720 and 6.766 seconds at 1440 x 1440, using the layered scene, 256^3 grid, and step 0.0125. Viewer FPS depends on the presentation machine and the current camera; use matched headless runs for backend comparisons.

## Call the API

```cpp
#include "fog/renderer.hpp"

fog::Scene scene{fog::make_volume(64)};
fog::RenderSettings settings;
settings.width = 720;
settings.height = 720;
settings.step_size = 0.025f;

auto renderer = fog::make_renderer("cpu");
fog::Image image;
fog::RenderStats stats = renderer->render(scene, settings, image);
fog::write_ppm(image, "outputs/frame.ppm", 1.3f);
```

The complete example is in `examples/render_api.cpp`:

```sh
make build/render_api
./build/render_api
```

Applications receive a common `Image` containing **linear floating-point RGB**, independent of presentation. The optional backend factories are already registered. The [team handoff](docs/team_handoff.md) explains how to implement them using the shared per-pixel model.

## Rendering model

- Deterministic, precomputed scalar density grid with x varying fastest.
- Perspective camera, bounded volume, and optional procedural floor/sky background.
- Clamp-to-edge manual trilinear density sampling.
- Front-to-back ray marching with midpoint sampling and a shortened final segment.
- Beer-Lambert transmittance and an unshadowed directional single-scattering source with a Henyey-Greenstein phase function.
- Fixed settings for every pixel, with no early ray termination.

The directional source is deliberately simple. Light-path shadow marching, multiple scattering, and fluid simulation are not implemented. The headless reference is static; temporal deformation is opt-in through the viewer's scene state. The floor is only a depth cue and clips integration when it occludes the volume.

The headless CLI retains a default `64^3` grid and the original `[-1,1]^3` fog box. Select `--scene layered --volume-size 256 --step-size 0.0125` for the larger layered workload. Step size is measured in world units. The viewer uses the Comparison settings above by default. All report experiments use step size 0.0125.

## Output and timing

| Output | Meaning |
| --- | --- |
| `.ppm` | 8-bit RGB after exponential exposure mapping and gamma 2.2 display encoding |
| `.png` | Native lossless PNG export; the standard-library PPM conversion helper also remains available |
| `.pfm` | Optional 32-bit linear RGB, suitable for future CPU/GPU error comparisons |
| `.json` | Headless settings/timing summary, or viewer per-frame settings, frame periods, FPS, and render times |

PFM uses little-endian float RGB and bottom-to-top rows. Use `python3 scripts/compare_pfm.py reference.pfm candidate.pfm` to compare linear RGB before tone mapping or quantization. Regenerate references from `fog-v1` before comparing with the corrected `fog-v2` lighting model.

```sh
./build/fog_render --warmup 1 --repeats 5 \
  --output outputs/timing.ppm --metrics outputs/timing.json
```

`render_ms` measures the serial pixel loop, including background shading, density sampling, and integration. It excludes image allocation, camera preparation, scene generation, file export, and PNG conversion. `call_wall_ms` covers the complete `render()` call, including validation and image allocation when needed. `scene_setup_ms` records volume generation and initial scene validation. `backend_init_ms` covers backend creation. The sample array excludes warmups and preserves the actual render thread count, along with optional kernel and transfer timings.

These CPU measurements are not CUDA kernel timings or viewer frame times. Formal experiments should run on Euler compute nodes. Record the CPU model and actual compiler flags with each experiment; the executable records the compiler version but does not infer arbitrary external build flags.

## Verification

```sh
make test
```

Checks cover manual interpolation, parallel/inside/missing ray-box intersections, integration against the homogeneous-volume analytical solution, occlusion and the final partial step, deterministic pixels, single-thread statistics, invalid inputs, PPM/PFM export, timing JSON, and PNG integrity.

### Compare backends against the serial reference

`scripts/validate.py` renders several small cases (all scenes, both cameras, odd image sizes) and checks that every available backend matches the serial CPU image. It also checks that serial is repeatable, that OpenMP gives the same image for different thread counts, and that CUDA block shapes give the same image. CUDA texture access is only reported, not pass or fail. It uses only the Python standard library.

```sh
# Local (laptop). Backends that are not built are skipped.
make
python3 scripts/validate.py

# Euler. OpenMP and CUDA must be built, or the run fails.
sbatch slurm/validate.sbatch
sbatch slurm/validate.sbatch --full   # adds the 720 x 720, 256^3 case
```

Limits: OpenMP must match exactly (RMSE 0, max abs 0). CUDA must stay within RMSE 1e-4 and max abs 1e-3 on linear RGB (change them with `--cuda-rmse` and `--cuda-abs`). OpenMP meets its limit at every tested thread count. In the report run at 720 x 720, the largest FP32 CUDA error was 6.3e-7 (5.6e-4 with the 8-bit grid). To include OpenMP locally, build with `-DFOG_ENABLE_OPENMP=ON` and pass that executable with `--exe`.

For OpenMP thread scaling, `scripts/thread_scaling.py` times the serial baseline and each thread count with one build and checks every image against serial. `sbatch slurm/openmp_scaling.sbatch` runs the sweep on Euler in one allocation. See [docs/openmp.md](docs/openmp.md).

Headless CMake build, also useful on compute nodes without a display:

```sh
cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF
cmake --build build-cmake
ctest --test-dir build-cmake --output-on-failure
./build-cmake/fog_render
```

## Project layout

See the [team handoff guide](docs/team_handoff.md) for the three roles, backend integration contract, and validation and benchmark steps.

```text
include/fog/       Math, density volume, public renderer and image API
src/               CPU renderer, shared OpenGL presenter, desktop app, CLI, and exports
examples/          Minimal API client
tests/             Analytical and end-to-end checks
scripts/           Viewer launcher, PFM comparison, and PNG conversion
slurm/             Euler jobs: validation, OpenMP scaling, report experiments, Nsight profiling
results/           Experiment summaries and Nsight Compute results from Euler
docs/design.md     Numerical conventions and backend contract
docs/openmp.md     OpenMP correctness and thread scaling
```

`sbatch slurm/experiments.sbatch` reruns all report experiments on one node, and `sbatch slurm/nsight.sbatch` reruns the Nsight Compute profiling.
