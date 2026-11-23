# OpenMP Backend: Correctness and Thread Scaling

## Implementation

[src/openmp_renderer.cpp](../src/openmp_renderer.cpp) implements the `openmp` backend on the shared per-pixel model.

- `prepare_frame()` validates the scene and settings, prepares the camera, and allocates the image before the parallel region and outside the timer. Invalid input throws before any worker thread starts.
- Each frame uses one parallel region. `--threads N` becomes its `num_threads` clause. Without `--threads`, the runtime default applies (`OMP_NUM_THREADS`, otherwise one thread per logical CPU). The renderer never changes the global OpenMP setting.
- Thread 0 records `omp_get_num_threads()` inside the region, so `cpu_threads` is the team size the runtime actually formed.
- Rows are handed out with `schedule(dynamic, 1)`. Each pixel is written once, by `shade_pixel()`, the same code the serial loop calls. See [Row schedule](#row-schedule) for why this is not the static schedule suggested in the handoff.
- `render_ms` spans the parallel region, including thread start-up and the closing barrier.

## Correctness

A pixel is computed by one thread with the same instructions as the serial loop, and nothing is accumulated across pixels. The image therefore does not depend on the team size or the schedule, as long as the serial and OpenMP files are compiled with the same flags. Flags such as `-ffast-math`, or ones that change FMA contraction, could break exact equality; the project builds use neither.

Local results on November 23, 2026 (Windows 11, MSVC 19.44 Release `/O2 /openmp`, OpenMP 2.0, AMD Ryzen 9 9950X3D with 16 cores and 32 threads):

- `scripts/validate.py --require openmp --threads 1,2,3,4,8,16,32,64 --full` gave 54 passed and 0 failed. All 48 OpenMP comparisons (five small cases and the 720 x 720, 256^3 case, at eight thread counts) had RMSE 0 and max abs 0, and every run reported the requested thread count. Counts above the image height leave some threads without rows.
- The serial image from a build without OpenMP matched the OpenMP build's serial and OpenMP images exactly: serial and 4 threads for the handoff smoke case, serial and 16 threads for the 720 x 720 case.
- The four schedules compared below (static, static with chunk 1, dynamic, guided) all produced the same image.
- GCC 13.3 with libgomp (Ubuntu 24.04 container on the same machine, built with the CMake flags by hand) compiled without warnings under `-Wall -Wextra -Wpedantic`. The core and CLI tests passed with and without OpenMP, `validate.py --threads 1,2,3,4,8,16,32 --full` gave 48 passed and 0 failed, and the serial-only build's 720 x 720 image matched the 8-thread image exactly. With `OMP_DYNAMIC=true` and 64 threads requested, the runtime formed 32 threads and `cpu_threads` reported 32.
- `ctest` passes with and without OpenMP. With OpenMP built, the core test compares 1, 2, 3, 4, and 16 threads with serial on a 23 x 13 image (more threads than rows), with and without the viewer's density deformation. Output buffers are filled with NaN first, so an unwritten pixel fails. It also checks the runtime default team, a negative thread request, and validation before the parallel region. The CLI test compares the 3-thread and default-team PFM files byte for byte with serial and checks the metrics fields. A renderer that skipped the last row failed both suites.

## Thread scaling (local pilot)

Workload: the benchmark default (`layered`, angled camera, no ground, background 0.02, 256^3 grid, step 0.0125) at 720 x 720 and 1440 x 1440, one build. [scripts/thread_scaling.py](../scripts/thread_scaling.py) ran 3 warmups and 20 timed renders at 720 x 720, and 2 warmups and 10 at 1440 x 1440. The process was limited to the even-numbered logical CPUs (affinity mask `0x55555555`), one per physical core, so no two threads shared a core. Speedup is the serial `call_wall_median_ms` divided by the OpenMP one.

| Threads | 720 x 720 wall ms | Speedup | Efficiency | 1440 x 1440 wall ms | Speedup | Efficiency |
| --- | --- | --- | --- | --- | --- | --- |
| serial | 1402.2 | 1.00 | | 6001.2 | 1.00 | |
| 1 | 1402.6 | 1.00 | 100% | 6042.3 | 0.99 | 99% |
| 2 | 709.7 | 1.98 | 99% | 3034.2 | 1.98 | 99% |
| 4 | 350.2 | 4.00 | 100% | 1503.4 | 3.99 | 100% |
| 8 | 173.7 | 8.07 | 101% | 731.9 | 8.20 | 102% |
| 16 | 89.6 | 15.65 | 98% | 395.1 | 15.19 | 95% |

The one-thread OpenMP render costs the same as serial, so the parallel region adds no measurable overhead. Without the affinity mask, 32 threads (two per core) measured 77.6 ms at 720 x 720, 13% below the pinned 16-thread time. Unpinned runs with 2 to 8 threads varied widely from run to run (1.40x and 2.15x at 2 threads in two unpinned runs with the dynamic schedule), likely because Windows placed two threads on one core or moved them between the CPU's two core complexes. These are desktop pilot numbers; formal results come from Euler.

## Row schedule

The handoff suggested a static row schedule. In the benchmark view, row cost is very uneven: rows that miss the fog box cost about 0.01 ms, and rows through the fog up to 2.9 ms. The top 60 of 720 rows have almost no work, and rows 120 to 479 (half the image) carry 74% of it.

`schedule(static)` gives each thread one contiguous block of rows, so the threads holding the fog rows finish last. A separate timing of every row on one thread predicts the best speedup each block split can reach on identical cores. The pinned measurements match it up to 8 threads.

| Threads | static blocks, predicted limit | static blocks | static, chunk 1 | dynamic, chunk 1 (used) |
| --- | --- | --- | --- | --- |
| 2 | 1.86 | 1.82 | 1.87 | 1.98 |
| 4 | 2.61 | 2.62 | 3.55 | 4.00 |
| 8 | 5.17 | 5.04 | 7.16 | 8.07 |
| 16 | 10.18 | 7.82 | 7.82 | 15.65 |

Speedups at 720 x 720 with the same affinity mask. A cyclic `schedule(static, 1)` balances the average row cost, but every thread still waits for the slowest core; at 16 threads it fell to the block result. `schedule(dynamic, 1)` lets each thread take the next row as soon as it is free, which also absorbs uneven core speed. With 720 or 1440 rows per frame, the shared row counter has no measurable cost. The schedule comparison used a temporary build with `schedule(runtime)` and `OMP_SCHEDULE` set to `static`, `static,1`, `dynamic,1`, or `guided`. Guided scheduling reached 3.40x at 4 threads and 6.76x at 8 without the mask, below dynamic. To repeat the comparison on Euler, make the same one-line change in a separate build.

## Reproduce

```bash
cmake -S . -B build-omp -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF -DFOG_ENABLE_OPENMP=ON
cmake --build build-omp --config Release --parallel
ctest --test-dir build-omp -C Release --output-on-failure
python3 scripts/validate.py --exe build-omp/fog_render --require openmp --threads 1,2,4,8 --full
python3 scripts/thread_scaling.py --exe build-omp/fog_render --threads 1,2,4,8
```

With Visual Studio generators, the executable is `build-omp/Release/fog_render.exe`. Keep the Windows checkout path short: MSBuild cannot write its tracking files under paths longer than 260 characters, and CMake then reports that no compiler was found.

On Euler, one job builds once and sweeps all thread counts in the same allocation:

```bash
sbatch slurm/openmp_scaling.sbatch                                  # 720 x 720, threads 1,2,4,8
sbatch slurm/openmp_scaling.sbatch -- --width 1440 --height 1440    # 1440 x 1440
sbatch --cpus-per-task=16 slurm/openmp_scaling.sbatch --threads 1,2,4,8,16
```

The job records `lscpu`, the CPUs the step may use, and the CMake cache, sets `OMP_PROC_BIND=close` and `OMP_PLACES=cores`, and writes the raw metrics plus `summary.csv` and `summary.json` to `outputs/scaling-<job-id>/`. It fails if any image differs from serial or any run reports a different thread count. If `lscpu` reports two threads per core, check in the log whether the allocated CPUs are separate cores. `slurm/validate.sbatch` also checks OpenMP at 1, 2, 4, and 8 threads, but it requires the CUDA build.
