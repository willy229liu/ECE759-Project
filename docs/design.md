# CPU Reference and Backend Contract

## Scope

Based on the team proposal read on October 27, 2026, the current milestone includes a functioning single-threaded CPU reference and a basic interactive OpenGL viewer. The proposal explicitly includes a basic OpenGL viewer and separate viewer frame-time/FPS measurements. The main performance study will compare CUDA variants on the same GPU. The proposal is the project plan; it is not an independently verified copy of the instructor's complete requirements.

## Data flow

```mermaid
flowchart LR
    A[DensityVolume + Scene] --> C[Renderer interface]
    B[RenderSettings] --> C
    C --> D[CPU serial loop / OpenMP slot / CUDA slot]
    D --> E[Image: linear float RGB]
    E --> P[Shared OpenGLPresenter]
    P --> U[Shared GLFW / ImGui app]
    U --> M[Shared FrameMeter and FPS panel]
    E --> F[PPM / PNG export]
    E --> G[PFM reference]
```

`Scene` owns the density grid. `VolumeView` is a lightweight pointer and grid-size descriptor. `RenderSettings` contains the image dimensions, step size, and extinction coefficient. The renderer fills a caller-owned `Image`; the interface does not depend on a window or graphics API.

The serial CPU implementation uses an ordinary nested loop. It creates no rendering worker threads. The scheduler may migrate that single thread between CPU cores. On Slurm, the template requests one CPU and uses core binding. The OpenMP backend runs the same per-pixel code in one parallel region per frame and hands rows to threads dynamically; see [openmp.md](openmp.md).

`OpenGLPresenter` accepts an `Image`, applies the shared display transform, and updates a 2D texture. It has no CPU- or GPU-specific rendering branch. The UI samples `FrameMeter` for FPS and frame milliseconds, while showing `RenderStats::render_ms` separately. `FrameMeter` averages actual start-to-start frame periods over an approximately half-second rolling window, including rendering, upload, UI, swap/presentation, event processing, and pacing. The backend selector keeps the same presenter and resets the meter on a successful switch. Frame captures include the actual backend per frame.

The desktop uses CMake with GLFW 3.4 and Dear ImGui 1.91.9b. It uses neither an Xcode project nor macOS-only viewer code. GLFW handles platform-specific window/input implementation internally. Windows builds use the same app sources with MSVC; compiler metadata also handles MSVC without relying on Clang's `__VERSION__` macro.

The user-facing entry point on all platforms is `scripts/run_viewer.py`. It provisions pinned build tools in a local virtual environment if CMake is unavailable, handles incremental compilation, and runs the viewer from the build directory. Native compilation artifacts are internal to this launch flow; application-bundle and standalone-executable packaging are not part of the project workflow.

The interactive app defaults to automatic camera orbit and smoothly deformed density sampling. The deformation is a displacement multiplied by `64*u.x*(1-u.x)*u.y*(1-u.y)*u.z*(1-u.z)`, so it vanishes at all box faces. The density grid remains precomputed. Zero displacement preserves the static CPU reference. This is an optional animation for the app, not a fluid simulation or a setting to mix into fixed-workload performance comparisons. The viewer exposes light intensity; its default light differs from the headless preset for visibility.

Normal startup now uses the larger `layered` scene and Comparison workload: `720 x 720` (square), `256^3`, and step `0.0125`. Eight plumes and three fog bands occupy a `4 x 3.2 x 4` world-space box. Preview remains available for faster interaction. The original static scene and CLI defaults remain available. See `cpu_workload.md` for the local pilot and timing boundaries. Viewer frame statistics now retain both actual frame periods/FPS and the settings used for each rendered frame.

Formal workload scaling runs headlessly on Euler at square image resolutions of `720 x 720` and `1440 x 1440`. The larger image has four times as many pixels. Hold the density grid, camera, scene, and march step fixed when measuring this resolution change. Interactive presentation uses `720 x 720`. Optional presentation comparisons can place two square views side by side.

## Numerical conventions

- All stored density and rendering arithmetic use `float`; timing and summary statistics use `double`.
- Rays have normalized directions and sample pixel centers. Image row zero is the top row.
- Grid index `(x,y,z)` maps to `(z*N + y)*N + x`. Grid vertices include both box faces, so a normalized coordinate `u` maps to `u*(N-1)`.
- Sampling clamps each normalized coordinate to `[0,1]`, fetches eight grid values, and explicitly interpolates in x, then y, then z.
- The original `fog` volume uses world-space bounds `[-1,1]^3`; `layered` uses `(-2,-1,-2)` through `(2,2.2,2)`. The procedural scene is generated once and reused across renders.
- Each ray is clipped to the volume and any closer floor intersection. Marching begins at box entry. Sample `i` is the midpoint of segment `i`; the last segment is clipped to box exit. Validation limits the box diagonal to one million step lengths.
- No density skipping, early ray termination, hardware texture interpolation, or fast-math flags are enabled by the default Make build.

For density `rho`, extinction coefficient `sigma`, segment length `ds`, source radiance `S`, accumulated color `C`, and transmittance `T`, each segment updates:

```text
alpha = -expm1(-sigma * rho * ds)
C     = C + T * alpha * S
T     = T * (1 - alpha)
```

The result is `C + T * background`. For this basic model, `S` is the componentwise product of albedo and directional-light radiance, multiplied by the Henyey-Greenstein phase function for the viewing/light angle. It is constant along a viewing ray. In `fog-v2`, the cosine is the dot product of the camera ray direction and the direction to the light. These vectors are both the reversals of physical photon travel, so positive anisotropy brightens a backlit volume. Regenerate earlier PFM references for comparisons. Illumination is unshadowed; no secondary light ray is marched.

For a homogeneous path of length `L`, the exact result is:

```text
T = exp(-sigma * rho * L)
color = S * (1-T) + background * T
```

The core test compares the discrete integration against this expression with a step size that does not divide `L`. This checks the update and final-segment handling independently of image appearance.

Display export applies `pow(1-exp(-exposure*max(color,0)), 1/2.2)`, then quantizes to 8 bits. The PFM export preserves linear floats. Exposure must never affect correctness comparisons between rendering backends.

## Backend extension points

[render_pixel.hpp](../src/render_pixel.hpp) is the shared per-pixel model. `prepare_frame` performs host-side validation, camera/lighting setup, and host image allocation. `PreparedFrame` owns only plain parameters and can be passed by value to a CUDA kernel. `shade_pixel` takes any sampler exposing `sample(Vec3)`, in normalized volume coordinates. `VolumeView` reads linear memory, and the shared `sample_density` routine can interpolate another fetcher's grid values.

The serial backend gives the reference loop, and OpenMP and CUDA have independent source files and factories. The registry, export, app and timing paths use the same synchronous `Renderer::render` interface. The CUDA backend will include the host image copy in synchronized wall time and viewer FPS. See the [team handoff](team_handoff.md) for the file-level implementation steps and timing fields.

## Current verification boundary

The Make build, CMake/Ninja desktop build, numerical tests, CLI tests, API example, PNG export, and a `256^3`-volume smoke render were checked locally on Apple Silicon. The native OpenGL app was launched and inspected with a functioning FPS panel and pause/resume controls. Animated frames produced different pixel hashes; paused frames matched exactly. CMake uses a Release build with the command-line Apple Clang compiler. The separate Make path defaults to `-O3 -std=c++17 -Wall -Wextra -Wpedantic`.

Euler single-CPU compilation, numerical tests, image export, and repeated timing were verified on November 20, 2026 in Slurm job 124975. A same-allocation resolution pilot in job 124977 produced 1.698 seconds per 720 x 720 frame and 6.766 seconds per 1440 x 1440 frame on an AMD EPYC 9254 with GCC 14.3.1. These headless times and local Apple M5 viewer FPS describe different hardware and camera configurations. The OpenMP backend and the headless Windows/MSVC build passed the numerical, CLI, and backend validation checks locally on November 23, 2026 ([openmp.md](openmp.md)). The CUDA backend, Euler OpenMP scaling, and Nsight profiling were finished later; their Euler results are in `results/`.

Reference documentation for later work:

- [NVIDIA CUDA Programming Guide](https://docs.nvidia.com/cuda/cuda-programming-guide/index.html)
- [CUDA texture object API](https://docs.nvidia.com/cuda/cuda-runtime-api/cuda_runtime_api/group__CUDART__TEXTURE__OBJECT.html)
- [CMake FindCUDAToolkit](https://cmake.org/cmake/help/latest/module/FindCUDAToolkit.html)
- [CMake FindOpenMP](https://cmake.org/cmake/help/latest/module/FindOpenMP.html)
