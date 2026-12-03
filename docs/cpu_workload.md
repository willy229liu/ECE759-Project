# Larger CPU Workload

## Goal and implementation

The interactive CPU renderer should take over 100 ms of actual rendering work per frame on the local development machine, corresponding to render throughput below 10 frames per second. Display FPS remains the common `FrameMeter` measurement.

The new `layered` preset contains eight cloud plumes and three wavy fog bands in a precomputed density grid. Its bounds run from `(-2,-1,-2)` to `(2,2.2,2)`, a `4 x 3.2 x 4` box. The original `fog` preset and its `2 x 2 x 2` box remain available. There are no new lighting effects or rendering worker threads.

Default Comparison settings are `720 x 720`, a `256^3` density grid, and a `0.0125` world-space march step. Preview uses `360 x 360`, `64^3`, and `0.05`. The Fog size control scales the bounds about the fixed lower face. Finer steps and longer paths through a larger box increase the number of density samples and integration updates. The density itself remains precomputed and reused across frames.

Compiler optimization and the CPU integration loop are retained. There is no artificial delay or low frame-rate cap. The existing presentation synchronization still applies to display FPS.

## Local pilot: October 30, 2026

Machine: Apple M5, arm64. Release build using the command-line Apple Clang compiler. These exploratory measurements use the earlier `fog-v1` lighting model on the local development machine.

| Measurement (taken at the earlier 640 x 360 size, before the square 720 x 720 default) | Settings | Observed result |
| --- | --- | --- |
| Original static fog, render loop only | 640 x 360, 64^3, step 0.025 | 23.54 ms median; 42.5 render-equivalent FPS |
| Larger layered static fog, render loop only | 640 x 360, 256^3, step 0.0125 | 159.35 ms median; IQR 5.91 ms; 6.28 render-equivalent FPS |
| Larger layered animated app | Default Comparison | 195.59 ms CPU render median; 4.87 median displayed FPS; displayed FPS range 4.11-5.06 |

Static rows use two warmups and seven measured renders. The animated row uses twelve frames and discards the first two, leaving ten samples. The animated camera and density deformation differ from the static headless reference. The rows describe different workloads and timing scopes; they do not measure an implementation speedup.

On November 15, 2026, the same animated Comparison pilot with `fog-v2` measured 203.63 ms median CPU render time, 208.59 ms median frame period, and 4.70 median displayed FPS on the local Apple M5. This run also discarded the first two of twelve frames.

## Reproduce

Start the normal interactive app:

```sh
python3 scripts/run_viewer.py
```

Capture frame timing and the final image:

```sh
python3 scripts/run_viewer.py --frames 12 \
  --capture outputs/layered.png --stats outputs/layered.json
```

Use `--paused` to freeze the starting camera and density deformation while continuing to render. Use `--workload preview` for the quick preset. Windows uses `python` with the same script and arguments.

For a static headless measurement, build the headless target and run:

```sh
make
./build/fog_render --scene layered --width 720 --height 720 \
  --volume-size 256 --step-size 0.0125 --warmup 2 --repeats 7 \
  --output outputs/layered-static.png --metrics outputs/layered-static.json
```

Viewer JSON records `render_ms`, `render_call_ms`, `frame_work_ms`, actual start-to-start `frame_period_ms`, rolling `viewer_fps`, image dimensions, grid size, step, scene preset, fog size, simulation time, and image hash. The hash covers the rendered linear float pixels (not the 8-bit display colors), so it does not depend on the GPU display shader. The first frame has no previous frame period, so its period and displayed FPS start at zero. Frame timing is measured by the existing shared meter for all rendering backends.

Keep the scene, camera, animation state, bounds, resolution, grid, step, and precision fixed when comparing CPU and future GPU implementations. Use Euler compute-node measurements for final project results. The optional OpenMP and CUDA slots await the parallel renderer implementations.
