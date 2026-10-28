# Fog Lab: Interactive CPU Volumetric Fog App

A small C++17 reference renderer for the [ECE 759 project proposal](https://docs.google.com/document/d/1c7Nj0IjxS6G_OWNE14HIIFzhGo17rmg2iL9wVTeFJP4/edit).
The app renders animated volumetric fog on **one CPU thread**, with an interactive OpenGL window, camera controls, and a live FPS panel. It uses one shared presentation and timing layer for the current CPU backend and future GPU backends.

## Run the desktop app

The desktop build uses **C++17 + CMake + GLFW + Dear ImGui**, with no Xcode project. CMake downloads fixed, hash-checked dependency versions on the first desktop build. See `THIRD_PARTY.md` for versions and licenses.

On this Mac, the already-built app can be launched with:

```sh
./build-app/fog_viewer.app/Contents/MacOS/fog_viewer
```

For a fresh command-line build on macOS or Linux:

```sh
python3 -m venv .venv-build
.venv-build/bin/python -m pip install -r requirements-build.txt
python3 scripts/run_viewer.py
```

If CMake and a C++17 compiler are already installed, `python3 scripts/run_viewer.py` is sufficient. The launcher configures CMake, builds the app, and starts it. macOS compilation uses the command-line compiler and SDK, without opening Xcode. On Linux, install the OpenGL/window-system development packages required by GLFW; the current CMake build uses GLFW's X11 and Wayland defaults.

### Windows / MSVC

Install Visual Studio 2022 or its Build Tools with **Desktop development with C++**, the Windows SDK, and CMake. In PowerShell at the project root:

```powershell
cmake -S . -B build-win -G "Visual Studio 17 2022" -A x64 -DFOG_BUILD_VIEWER=ON
cmake --build build-win --config Release --parallel 2
ctest --test-dir build-win -C Release --output-on-failure
.\build-win\Release\fog_viewer.exe
```

The same C++ sources and CMake configuration are used on all platforms. Windows compilation has a prepared GitHub Actions workflow but has not yet been executed or graphically tested in this session. No Windows executable is claimed as validated.

### Controls

| Control | Action |
| --- | --- |
| Left drag over image | Orbit the camera; disables automatic orbit |
| Mouse wheel over image | Zoom |
| Space / Pause | Pause or resume fog animation and automatic orbit |
| R / Reset camera | Restore the starting camera |
| Orbit camera / Animate fog | Toggle camera motion and density deformation independently |
| Scene, extinction, light, exposure | Change the scene and appearance live |
| Quality controls | Change render resolution, volume size, and ray step |
| Save PNG | Save the rendered image under `Pictures/FogLab` in the user directory |
| Esc | Close the app |

The controls panel scrolls on smaller windows. The fog animation deforms sampling positions in a **precomputed density field**; it is a visual animation, not a fluid simulation. Pausing freezes the scene while the rendering and display loop continues.

### Shared display and FPS

```text
CPU Renderer  ──┐
               ├── Image (linear RGB) ── OpenGLPresenter ── same window and controls
GPU Renderer* ─┘                                  │
                                            same FrameMeter
* future backend
```

`src/opengl_presenter.cpp` owns the OpenGL texture and common display transform. `include/fog/frame_meter.hpp` measures rolling frame periods. Neither component selects a rendering backend. `src/viewer.cpp` calls the chosen `Renderer` through the common API and composes the shared UI.

**FPS** uses a rolling average of start-to-start frame periods, including CPU rendering, conversion, upload, UI work, presentation, and pacing. **Frame** is the corresponding average frame period in milliseconds. **Render** is the renderer's own measured pixel-loop time for the current CPU backend. These are separate values; FPS is not computed as `1000 / render_ms`.

Only the CPU backend is implemented today. A future CUDA renderer will return the same `Image` and use this existing display and FPS code. GPU event timing, when added, will be a separate backend measurement. OpenGL can use the graphics driver for presentation; all current density sampling and ray marching happen on the calling CPU thread.

For repeatable app smoke checks with a desktop display:

```sh
python3 scripts/run_viewer.py --frames 20 --capture outputs/live.png --stats outputs/live.json
python3 scripts/run_viewer.py --paused --frames 6 --stats outputs/paused.json
```

Animated frames were checked to differ, paused frames to match, and the live pause/resume controls and FPS panel were inspected on macOS. An opt-in desktop smoke test is available as `python3 tests/test_viewer.py <path-to-viewer-executable>`. Headless numerical tests remain independent of the desktop app.

## Headless CPU reference

The headless renderer needs a C++17 compiler and Make. This target uses only the C++ standard library. Python 3 is needed only for helper scripts and CLI tests. `requirements.txt` documents the absence of third-party Python runtime dependencies.

On macOS, install the Apple command-line developer tools if `c++` or `make` is missing:

```sh
xcode-select --install
```

On Linux, use your system's C++ development tools, or load the appropriate compiler module on Euler. GCC 9+ or a recent Clang with C++17 filesystem support is suitable.

Run from the project root:

```sh
make
./build/fog_render
./build/fog_render --output outputs/fog.png
```

Open `outputs/fog.png` to see the result. The default scene contains a bounded fog volume above a checkerboard floor. Headless rendering works without a display server.

```sh
# Small preview
./build/fog_render --width 320 --height 180 --volume-size 64 \
  --step-size 0.04 --output outputs/preview.ppm

# CPU reference with the proposal's 256^3 volume
./build/fog_render --backend cpu --width 640 --height 360 \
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

The basic version supports `--backend cpu`. Requesting another backend produces an error. There is no automatic backend fallback.

## Call the API

```cpp
#include "fog/renderer.hpp"

fog::Scene scene{fog::make_volume(64)};
fog::RenderSettings settings;
settings.width = 640;
settings.height = 360;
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

Applications receive a common `Image` containing **linear floating-point RGB**, independent of presentation. A future GPU renderer can implement the same `Renderer` interface and register in `make_renderer()`. Scene generation, CLI configuration, and image export can remain shared.

## Rendering model

- Deterministic, precomputed scalar density grid with x varying fastest.
- Perspective camera, bounded volume, and optional procedural floor/sky background.
- Clamp-to-edge manual trilinear density sampling.
- Front-to-back ray marching with midpoint sampling and a shortened final segment.
- Beer-Lambert transmittance and an unshadowed directional single-scattering source with a Henyey-Greenstein phase function.
- Fixed settings for every pixel, with no early ray termination.

The directional source is deliberately simple. Light-path shadow marching, multiple scattering, and fluid simulation are not implemented. The headless reference is static; temporal deformation is opt-in through the viewer's scene state. The floor is only a depth cue and clips integration when it occludes the volume.

The default density grid is `64^3` for a quick start. Select `--volume-size 256` for the proposal workload. The box spans `[-1,1]^3`; `--step-size` is measured in these world units. The two final experimental step sizes still need to be selected in a pilot run.

## Output and timing

| Output | Meaning |
| --- | --- |
| `.ppm` | 8-bit RGB after exponential exposure mapping and gamma 2.2 display encoding |
| `.png` | Native lossless PNG export; the standard-library PPM conversion helper also remains available |
| `.pfm` | Optional 32-bit linear RGB, suitable for future CPU/GPU error comparisons |
| `.json` | Settings, compiler version, raw timing samples, median, and IQR |

PFM uses little-endian float RGB and bottom-to-top rows. Compare future backend outputs in linear RGB before tone mapping or quantization.

```sh
./build/fog_render --warmup 1 --repeats 5 \
  --output outputs/timing.ppm --metrics outputs/timing.json
```

`render_ms` measures the serial pixel loop, including background shading, density sampling, and integration. It excludes image allocation, camera preparation, scene generation, file export, and PNG conversion. `call_wall_ms` covers the complete `render()` call, including validation and image allocation when needed. `scene_setup_ms` records volume generation and initial scene validation. Warmups are omitted from the sample array.

These CPU measurements are not CUDA kernel timings or viewer frame times. Formal experiments should run on Euler compute nodes. Record the CPU model and actual compiler flags with each experiment; the executable records the compiler version but does not infer arbitrary external build flags.

The serial Slurm template requests one CPU:

```sh
# Submit from the project root. Add the account and partition flags for your allocation.
sbatch slurm/cpu_reference.sbatch
```

The Slurm template has not been executed on Euler. Its step size and repeat count are starting settings for the CPU reference, not finalized experiment settings.

## Verification

```sh
make test
```

Checks cover manual interpolation, parallel/inside/missing ray-box intersections, integration against the homogeneous-volume analytical solution, occlusion and the final partial step, deterministic pixels, single-thread statistics, invalid inputs, PPM/PFM export, timing JSON, and PNG integrity.

Headless CMake build, also useful on compute nodes without a display:

```sh
cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF
cmake --build build-cmake
ctest --test-dir build-cmake --output-on-failure
./build-cmake/fog_render
```

## Project layout and next steps

```text
include/fog/       Math, density volume, public renderer and image API
src/               CPU renderer, shared OpenGL presenter, desktop app, CLI, and exports
examples/          Minimal API client
tests/             Analytical and end-to-end checks
scripts/           Cross-platform app launcher and PNG conversion helper
slurm/             Single-CPU Euler job template
docs/design.md     Numerical conventions and future backend contract
```

The serial CPU renderer and basic interactive OpenGL viewer are implemented. OpenMP, CUDA global-memory and texture variants, block-shape sweeps, Nsight profiling, and final plots remain future work. The existing `Renderer` boundary is the extension point; those backend implementations have not been added or validated.
