# Team Handoff for the Fog Renderer

The team can work in parallel on OpenMP, CUDA, and integration. Each renderer takes the same scene and render settings and fills the same linear RGB image. The existing CLI uses that image for validation and benchmarking, and the existing viewer uses it for the live demo.

This plan starts from `main` at `96ba40e`, verified on November 15, 2026. That revision provides the serial CPU renderer, the headless CLI, the interactive viewer, and a one-CPU Slurm job template. The three roles below are open for teammates to choose. The integration owner keeps the shared interfaces coordinated across branches.

## 1. Choose a role

| Role | Start here | First handoff | Final handoff |
| --- | --- | --- | --- |
| **OpenMP and validation** | `src/cpu_renderer.cpp`, `tests/test_core.cpp`, `tests/test_cli.py` | An OpenMP renderer that can run with one or more threads, plus a PFM comparison script that works with serial output today | A correctness summary and a CPU thread-scaling plot |
| **CUDA** | `include/fog/renderer.hpp`, `include/fog/volume.hpp`, `src/cpu_renderer.cpp` | A headless CUDA baseline on an Euler GPU and its first PFM and timing output | Block and memory-access comparisons, timing data, and an explanation of the bottlenecks supported by the available profiling evidence |
| **Integration and benchmarking** | `CMakeLists.txt`, `src/main.cpp`, `src/viewer.cpp`, `slurm/` | Shared build options and backend registration, a serial reference PFM, and a serial Euler smoke run | A viewer that switches backends, reproducible Slurm jobs, and plots comparing the three backends |

Use separate branches based on `main`. The OpenMP owner leads the CPU pixel-loop extraction. The CUDA owner leads the device implementation in a separate `.cu` file. The integration owner coordinates changes to `include/fog/renderer.hpp`, `CMakeLists.txt`, the central factory, `src/main.cpp`, and `src/viewer.cpp`. Agree on how each backend is constructed before editing those shared pieces. Merge any small interface or build change that both backend branches need early so the branches can incorporate it.

## 2. Produce a reference image before connecting a backend

Run the following from the repository root on macOS or Linux. It builds and tests the current CPU code and saves a small static image, its linear RGB reference, and timing metadata.

```bash
make test
./build/fog_render --backend cpu --scene layered --camera angled \
  --width 160 --height 90 --volume-size 64 --step-size 0.025 \
  --warmup 1 --repeats 3 --output outputs/cpu-smoke.png \
  --linear-output outputs/cpu-smoke.pfm --metrics outputs/cpu-smoke.json
```

On Windows, use the CMake build in the [README](../README.md#verification) with `--config Release` for the build and `-C Release` for CTest if using Visual Studio. The headless executable is then `build-cmake/Release/fog_render.exe` with that generator. Run the smoke command with the same arguments. For the existing desktop viewer, use `python3 scripts/run_viewer.py --workload preview` on macOS/Linux or `python scripts/run_viewer.py --workload preview` on Windows. [Environment setup](../README.md#set-up-and-run-the-desktop-viewer)

For the first cluster check, run `sbatch slurm/cpu_reference.sbatch` from the repository root on Euler. It uses its own quick CPU settings and writes output paths containing the job ID. Use the same scene and render arguments for all backends when collecting comparison data. [Euler setup](../README.md#run-on-euler)

## 3. Connect each backend to the same interface

Implement `name()` and `render(const Scene&, const RenderSettings&, Image&)` from [`Renderer`](../include/fog/renderer.hpp). A completed `render()` fills `Image::width`, `Image::height`, and the caller-owned `Image::pixels`. The pixel at `(x, y)` lives at `y * width + x`, with the top row first and `float` linear RGB channels. The image must be ready for CPU access on return so either the CLI can write it to PFM or the viewer can upload it.

Use the same camera basis and pixel centers, ray box intersection, floor clipping, density sampling, and integration as the serial renderer. Density is a contiguous `float` grid with x varying fastest. Map each clamped coordinate to `u * (N - 1)` and interpolate x, then y, then z. Keep the midpoint sample and clipped final step. Formal tests use a static scene with zero `density_offset`. The viewer also supplies a changing camera, bounds, and `density_offset` as the user changes controls or the animation advances. [Numerical conventions](design.md#numerical-conventions) · [Serial implementation](../src/cpu_renderer.cpp) · [Density layout](../include/fog/volume.hpp)

### OpenMP and validation

1. Extract the serial per-pixel work and read-only frame data so both CPU implementations can call the same code. Validate settings, prepare camera data, and size the output buffer before entering the parallel region.
2. Start by distributing image rows with a static schedule. Each iteration writes to distinct pixels. Keep per-ray state local and record the actual OpenMP team size from inside the parallel region. The serial backend should still execute its own single-thread loop.
3. Deliver the PFM comparator independently of the OpenMP renderer. Read the `PF` header, dimensions, byte order, and scale. Our writer emits little-endian floats with rows stored bottom-up. Check that the dimensions and payload match, reject nonfinite values, and compute RMSE over all RGB channel samples and maximum absolute channel error. Report the worst pixel and channel. Accept explicit error thresholds and return a failing exit code when a check fails. A file compared to itself should give zero, and changing a known pixel should produce a nonzero error at that location. [Existing PFM writer](../src/image.cpp)
4. Compare one-thread OpenMP and multi-thread OpenMP against serial. With shared per-pixel arithmetic in the same build, expect exact or near-exact results. Record measured error and the agreed tolerance. Test thread scaling at 1, 2, 4, and 8 threads where the Slurm allocation permits, and record the actual counts.

### CUDA

1. Confirm the Euler allocation can run a CUDA executable. Capture GPU model, driver, toolkit and host compiler versions, and Slurm job ID. Build and test the headless target first. Confirm whether profiling counters are accessible in that allocation before scheduling a full sweep.
2. Start with one GPU thread per pixel and check both image dimensions before writing. Transfer the CPU-generated density grid as `float` global memory. Pass plain device parameters for camera, lighting, bounds, and rendering options. Implement manual trilinear interpolation using the same sample coordinates and boundary behavior as the serial code. Test a width and height that leave a partial block at the edges, such as `161 × 91`.
3. Pass the PFM checks on a small case and one full-size case. Record errors, compiler flags, and any tolerance needed for floating-point differences. Keep fast math off for the first comparison. Check CUDA errors, reuse buffers across renders where practical, and make upload invalidation explicit if density data are cached. The viewer must pick up density changes even when grid dimensions stay the same. Keep density upload, kernel execution, and output copy visible in the timing policy.
4. Sweep launch shape with global-memory sampling fixed. A small first sweep can compare `16×16` and `32×8` for shape at the same thread count, then `16×8` for a smaller block. Pick one launch shape for the global-memory versus texture comparison. Use point texture reads with manual interpolation for that comparison. Evaluate hardware filtering or 8-bit density as an optional experiment with its own error results after the baseline and controlled sweeps work.
5. Profile the baseline and one representative improved configuration if Euler permits it. Save evidence on memory throughput and cache behavior, occupancy and registers, and branch or warp behavior. Use the available evidence to explain what limits the kernel. [Nsight Compute profiling sections](https://docs.nvidia.com/nsight-compute/ProfilingGuide/index.html#sections-and-rules)

### Integration and benchmarking

1. Add optional OpenMP and CUDA build paths in CMake. The proposed flags are `FOG_ENABLE_OPENMP` and `FOG_ENABLE_CUDA`. Keep the CPU build usable by default. Link `OpenMP::OpenMP_CXX` when OpenMP is enabled and enable the CUDA language only for a requested CUDA build. Keep `FOG_BUILD_VIEWER=OFF` available for Euler. [CMake FindOpenMP](https://cmake.org/cmake/help/v3.24/module/FindOpenMP.html) · [CMake enable_language](https://cmake.org/cmake/help/v3.24/command/enable_language.html)
2. Register backend names `cpu`, `openmp`, and `cuda` at one factory boundary. Preserve the current `make_renderer("cpu")` entry point. Agree with the backend owners on how to pass thread count, block dimensions, and density access mode. Suggested CLI names are `--threads`, `--block-x`, `--block-y`, and `--density-access`. These flags and backend names beyond `cpu` are proposed. Update `--help` and `--list-backends` together with supported behavior. Use a clear error if the requested backend is absent from the build or cannot run on the current machine.
3. In `src/main.cpp`, replace hard-coded CPU labels in console and JSON with the selected backend and its actual statistics. Keep per-run scene parameters and per-repetition times in JSON. Agree on named fields and units for CUDA kernel time and synchronized wall time. Keep serial `render_ms` meaningful for existing users of the CPU benchmark.
4. Connect the viewer to the same factory. Retain the selected scene, camera, and render settings when switching backends. Keep its existing texture upload and frame meter. Label per-frame metrics by backend or start a new capture on switch, and reset the rolling FPS window so it reflects the new backend. Rehearse on a machine with a working display and NVIDIA CUDA support for the full live comparison. Save a recorded comparison as a demo backup. [Viewer](../src/viewer.cpp) · [Frame meter](../include/fog/frame_meter.hpp)

Once registration is connected, the headless acceptance check should look like the following. `build-euler` is the proposed CMake build directory with OpenMP and CUDA enabled. The backend flags in this example still need implementation.

```bash
smoke=(--scene layered --camera angled --width 160 --height 90
       --volume-size 64 --step-size 0.025 --warmup 1 --repeats 3)
./build-euler/fog_render "${smoke[@]}" --backend openmp --threads 4 \
  --output outputs/openmp-smoke.png --linear-output outputs/openmp-smoke.pfm \
  --metrics outputs/openmp-smoke.json
./build-euler/fog_render "${smoke[@]}" --backend cuda \
  --output outputs/cuda-smoke.png --linear-output outputs/cuda-smoke.pfm \
  --metrics outputs/cuda-smoke.json
```

Generate the matching serial PFM on the same machine with the same `smoke` arguments. Compare both candidate PFMs against it before expanding the workload or reporting speedup.

## 4. Agree on the measurement and handoff format

Use `layered`, `angled`, `256³` density, and a fixed static scene for the first full comparison. Change resolution between `640 × 360` and `1280 × 720`, and pilot `0.025` and `0.0125` as the two ray step sizes. Confirm final settings together. Hold density, camera, bounds, extinction, precision, and lighting constant within each backend comparison. A useful test order is the small smoke case, one full-size pilot, and then the full matrix.

| Measurement | Collect | Compare |
| --- | --- | --- |
| Backend runtime | Synchronized wall time for obtaining the completed host image, with the same boundary for all backends | `median(serial wall ms) / median(backend wall ms)` for the same workload |
| CUDA kernel runtime | CUDA events around the kernel, plus wall time with required transfers | `median(baseline kernel ms) / median(variant kernel ms)` on the same GPU and workload |
| Viewer FPS and frame time | The shared viewer frame meter with the same scene and window settings | Report as demo behavior alongside the selected backend and settings |
| Image error | Linear RGB PFMs from the serial reference and candidate renderer | RMSE and maximum absolute channel error with the threshold and worst location |

Run the formal tests through Slurm on Euler compute nodes. Where possible, collect the serial, OpenMP, and CUDA rows for a comparison in the same allocation. Warm up each configuration and record at least 30 timed repetitions. Report the median and interquartile range. For CUDA, record whether density upload happens once or per render and report one-time setup separately when it is outside the timed loop. Keep profiling runs separate from timing runs. [Existing CPU job template](../slurm/cpu_reference.sbatch) · [CUDA timing](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/index.html#timing)

Each handoff should contain the branch or commit, exact command and build flags, workload parameters, hardware and toolchain details, and Slurm job ID when applicable. Include the raw JSON or CSV, PFM comparison output, and the path to any larger artifacts. Share large images and profiler captures by link or path since `outputs/` is ignored by Git. This lets another teammate reproduce the result without reconstructing the command from a plot. [Outputs and timing in the current CLI](../README.md#output-and-timing)

## 5. Line up the handoffs

| When | What the team should have |
| --- | --- |
| **First check-in** | One owner per role, an Euler GPU access check, a serial PFM that everyone can use, and agreement on backend names and timing fields |
| **Before full benchmark runs** | OpenMP and CUDA can produce a matched headless frame. Both pass the agreed image checks. The viewer can switch between the available backends. |
| **Before the demo rehearsal** | The formal timing matrix and raw data are available, the CUDA sweeps are explained, and each owner has contributed their methods and results to the report and slides. |

For the presentation, the OpenMP owner can cover validation and CPU scaling, the CUDA owner can cover GPU design and profiling, and the integration owner can run the demo and explain the combined results. Confirm speaking roles and the presentation slot as a team.
