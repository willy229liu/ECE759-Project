# Team Handoff

Start all three branches from the current `main`. OpenMP and CUDA each have an implementation file and build switch. Both use the same per-pixel model, renderer factory, launch options, image export, OpenGL presenter, and FPS panel. The serial CPU backend is the running reference. The optional backend slots report their status through `--list-backends` while their implementations are in progress.

## Choose a role

| Role | Start here | First check-in | Final evidence |
| --- | --- | --- | --- |
| OpenMP and CPU validation | [src/openmp_renderer.cpp](../src/openmp_renderer.cpp) | One and four OpenMP threads produce the same PFM as serial | Correctness summary and CPU thread scaling |
| CUDA implementation and profiling | [src/cuda_renderer.cu](../src/cuda_renderer.cu) | Global-memory backend renders a matched frame on an Euler GPU | Block and density-access sweeps, kernel/transfer measurements, and profiling |
| Integration, benchmarks, and demo | [slurm/benchmark.sbatch](../slurm/benchmark.sbatch), [scripts/compare_pfm.py](../scripts/compare_pfm.py) | Produce the serial reference and run a serial Slurm smoke job | Reproducible runs, plots, live demo, and recorded backup |

Backend work can stay in the corresponding implementation file and backend-specific helpers or tests. The existing CMake options, CLI, viewer, and timing schema already cover the planned experiments. Integration work can begin against the serial reference while the other branches implement their backends.

## Build and take a reference image

The default viewer launch remains `python3 scripts/run_viewer.py` on macOS/Linux and `python scripts/run_viewer.py` on Windows. See the [README](../README.md#set-up-and-run-the-desktop-viewer) for system tools. Use the headless CMake build on Euler. CMake 3.24+ and a C++17 compiler are required. Load the appropriate compiler and CUDA toolkit modules for the allocation before configuring.

```bash
# CPU reference. Add either or both build flags in the appropriate environment.
cmake -S . -B build-team -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF
# OpenMP flag: -DFOG_ENABLE_OPENMP=ON
# CUDA flag:   -DFOG_ENABLE_CUDA=ON
cmake --build build-team --config Release --parallel
ctest --test-dir build-team -C Release --output-on-failure
./build-team/fog_render --list-backends
```

For Visual Studio's multi-configuration builds, use `build-team/Release/fog_render.exe` for the headless commands. OpenMP requires CMake to find an OpenMP runtime for the chosen host compiler. CUDA requires NVIDIA's toolkit and a supported host compiler. Use a separate build folder when changing toolchains. Use `-DCMAKE_CUDA_ARCHITECTURES=<compute capability>` if the allocation requires an explicit CUDA architecture. Backend status distinguishes a disabled build from a backend that is built and cannot render.

On macOS with Apple Clang, Homebrew's `libomp` provides the optional OpenMP runtime. Set its prefix for CMake discovery before launching. [Homebrew libomp](https://formulae.brew.sh/formula/libomp)

```bash
brew install libomp
CMAKE_PREFIX_PATH="$(brew --prefix libomp)" python3 scripts/run_viewer.py --build-openmp --list-backends
```

```bash
smoke=(--scene layered --camera angled --width 97 --height 53 --volume-size 32 --step-size 0.05)
./build-team/fog_render "${smoke[@]}" --backend cpu \
  --output outputs/ref.ppm --linear-output outputs/ref.pfm --metrics outputs/ref.json
```

The odd image dimensions also exercise partial CUDA blocks. Regenerate any older CPU references because the corrected scattering angle changes the model to `fog-v2`. Use the same build, scene options, and model version when comparing implementations.

## OpenMP owner

1. Implement the class, `make_openmp_renderer(options)`, and the readiness hook in [src/openmp_renderer.cpp](../src/openmp_renderer.cpp). Return the factory name `openmp` and have `openmp_unavailable_reason()` return an empty string when the implementation is ready.
2. Call `prepare_frame(scene, settings, image)` outside the parallel region. Capture the read-only `scene.volume.view()` once, then distribute rows with a static schedule and write each result to `image.pixels[pixel_index(x, y, settings.width)]` using `shade_pixel(frame, x, y, volume)`. See the [serial loop](../src/cpu_renderer.cpp) for the sequence.
3. Use `options.threads` as the request. Zero delegates to the OpenMP runtime. Record the actual count from `omp_get_num_threads()` inside the render region, once per render. Measure `render_ms` around the region, including parallel startup and completion. Keep image allocation and camera prep outside that timer.
4. Validate one thread and multiple threads against the same serial PFM. Expect identical or closely matching output within the same build. Collect 1, 2, 4, and 8 thread measurements where the allocation permits and report the actual thread count.

```bash
./build-team/fog_render "${smoke[@]}" --backend openmp --threads 4 \
  --output outputs/omp.ppm --linear-output outputs/omp.pfm --metrics outputs/omp.json
python3 scripts/compare_pfm.py outputs/ref.pfm outputs/omp.pfm --max-rmse 0 --max-abs 0
```

Status, November 23, 2026: implemented and validated locally. The loop uses `schedule(dynamic, 1)` instead of a static schedule because row cost varies widely; the image still matches serial exactly at every team size. [openmp.md](openmp.md) has the correctness summary, the local scaling pilot, and the Euler scaling job `slurm/openmp_scaling.sbatch`.

## CUDA owner

1. Implement `make_cuda_renderer(options)` in [src/cuda_renderer.cu](../src/cuda_renderer.cu). Return the name `cuda`. Have `cuda_unavailable_reason()` check runtime/device availability and return a short explanation or an empty string. In the factory check block dimensions against the selected device's limits. Preserve the requested density-access mode in `BackendOptions`.
2. Use `prepare_frame()` on the host and pass its compact `PreparedFrame` by value to the included `render_global_pixels` starter kernel. It already covers pixel indexing, partial blocks, camera rays, and the march. Allocate device volume and image buffers, upload the `N³` density floats, and pass a `VolumeView` containing the **device** pointer and grid size. The host `Scene` and `Image` own STL storage. Pass plain parameters and device pointers to the kernel.
3. Start by uploading density on every call and reusing device allocations where possible. The viewer can swap in a different density grid of the same size even when the volume dimensions stay fixed. Any caching optimization needs a reliable invalidation policy and an explicit timing record. Camera, bounds, and density offset are per-frame parameters.
4. Return after the linear host image is usable. Check launch, copy, and synchronization errors, and release device resources when the renderer is destroyed. Set `cpu_threads = 0`, `render_ms = kernel_ms`, and measure `kernel_ms` with CUDA events around the launch. Report density upload and image download separately when measured. The caller measures the synchronized full render call.
5. For point textures, use a fetcher whose `at(x,y,z)` uses unnormalized point samples at the voxel centers `(x+0.5, y+0.5, z+0.5)`. Its `sample(p)` can call the shared `sample_density(fetcher, size, p)` in [volume.hpp](../include/fog/volume.hpp). Use the same trilinear arithmetic as global memory for the first comparison. Treat hardware interpolation as a separate quality experiment. Start with default floating-point behavior and compare before trying fast math.

```bash
./build-team/fog_render "${smoke[@]}" --backend cuda --block-x 16 --block-y 16 --density-access global \
  --output outputs/gpu.ppm --linear-output outputs/gpu.pfm --metrics outputs/gpu.json
python3 scripts/compare_pfm.py outputs/ref.pfm outputs/gpu.pfm
```

The comparator reports RMSE across RGB samples, maximum absolute channel error, and the position of the worst channel using top-left image coordinates. Add `--max-rmse` and `--max-abs` with the tolerances chosen after the pilot. Check both the smoke case and a full-size scene before timing. [CUDA timing](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/index.html#timing) · [Texture objects](https://docs.nvidia.com/cuda/cuda-runtime-api/group__CUDART__TEXTURE__OBJECT.html)

## Integration and benchmarking owner

Use `slurm/cpu_reference.sbatch` for the first CPU smoke job. The general script accepts headless render arguments, makes a separate build by job ID, and records the CMake cache and compile commands when generated. Add the account, partition, and GPU flags used by the Euler allocation. Set the number of CPUs per task to cover any OpenMP thread request.

```bash
sbatch slurm/cpu_reference.sbatch
sbatch slurm/benchmark.sbatch cpu
sbatch --cpus-per-task=4 slurm/benchmark.sbatch openmp --threads 4
sbatch --gres=gpu:1 slurm/benchmark.sbatch cuda --block-x 16 --block-y 8 --density-access global
```

For example, a 1440-square CPU timing run with three warmups and fifty measured frames can be submitted with the existing script.

```bash
sbatch slurm/benchmark.sbatch cpu --width 1440 --height 1440 --warmup 3 --repeats 50
```

Each formal run writes `outputs/bench-<job-id>-<backend>.{ppm,pfm,json}` plus build provenance. The default is an angled `layered` scene, `720 × 720` square image, `256³` grid, and `0.0125` world-unit step, with no floor and a solid dark background (`--no-ground --background 0.02`). Use `1440 × 1440` as the second square resolution, with `0.025` as the other pilot step size. Run both image sizes headlessly on Euler; use `720 × 720` for the interactive presentation. Use identical workload arguments within each comparison and retain the logs, raw timings, compiler/toolkit, hardware, CPU affinity, and job metadata. For same-node measurements, build all enabled backends in a single allocation and run the CLI with the same arguments for each. Warm up each configuration and collect 30 or more timed repetitions. Keep profiling separate from the timing runs.

| Metric | Field and interpretation |
| --- | --- |
| Headless runtime | `samples[].call_wall_ms` and `call_wall_median_ms` cover the synchronous render call including needed setup and transfers. Compare serial and parallel with this same boundary. |
| Backend work | `render_ms` covers the serial/OpenMP loop or CUDA kernel. Use `kernel_ms` for CUDA-only comparisons and `upload_ms`/`download_ms` for measured transfers. |
| Setup | `backend_init_ms` covers factory creation. `scene_setup_ms` covers scene creation and validation. Report warmup and any setup or caching policy. |
| Viewer | `frames[].backend`, `render_call_ms`, `frame_period_ms`, and `viewer_fps` record the active backend and shared frame meter. The reset frame starts at zero. |

If a presentation comparison needs two views, place two square images side by side with the same image size, scene, camera, and simulation time. Measure backend performance independently of the combined presentation layout.

For a live demo, start on a display-equipped machine. Build both optional backends when the toolchain provides them and use the backend selector. CUDA flags configure that renderer when selected; switching preserves the current scene, render settings, and camera. Build flags select separate launcher build folders.

```bash
python3 scripts/run_viewer.py --build-openmp --build-cuda --list-backends
python3 scripts/run_viewer.py --build-openmp --build-cuda --backend cpu --threads 4 \
  --block-x 16 --block-y 8 --density-access global
```

## Merge and rehearsal checkpoints

1. Confirm role choices, Euler GPU access, and a shared serial PFM.
2. Merge the backend branches after matched serial/OpenMP/CUDA images pass the agreed tolerances. Check live switching, including resetting the FPS window and changing the density grid without changing its size.
3. Keep the raw matrix, figures, and a recorded demo with the report. OpenMP can cover validation and CPU scaling, CUDA can cover device design and profiling, and integration can run the demo and explain end-to-end results.
