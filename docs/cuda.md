# CUDA Renderer: Build, Usage, and Evaluation

## 1. Building

The CUDA renderer can be compiled with floating-point fused multiply-add (FMA) either enabled or disabled. Separate build directories allow us to compare both configurations without rebuilding between experiments.

### FMA Enabled

```bash
cmake -S . -B build-fma-on \
  -DCMAKE_BUILD_TYPE=Release \
  -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_CUDA=ON \
  -DCMAKE_CUDA_ARCHITECTURES=native \
  -DCMAKE_CUDA_FLAGS="--fmad=true"

cmake --build build-fma-on -j$(nproc)
```

### FMA Disabled

```bash
cmake -S . -B build-fma-off \
  -DCMAKE_BUILD_TYPE=Release \
  -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_CUDA=ON \
  -DCMAKE_CUDA_ARCHITECTURES=native \
  -DCMAKE_CUDA_FLAGS="--fmad=false"

cmake --build build-fma-off -j$(nproc)
```

**Note:** `--fmad=true` permits the compiler to combine floating-point multiplication and addition into a single fused operation. `--fmad=false` disables this contraction. The latter can improve numerical consistency with the CPU reference implementation.

The `native` architecture setting configures the build for the GPU available on the build machine.

---

## 2. Running the Renderer

The following examples use `build-cmake`. Replace this executable path with `build-fma-on/fog_render` or `build-fma-off/fog_render` to run a specific FMA configuration.

### Default Configuration

```bash
./build-cmake/fog_render \
  --backend cuda \
  --output outputs/default.ppm
```

### Custom CUDA Block Dimensions (32 × 8)

```bash
./build-cmake/fog_render \
  --backend cuda \
  --block-x 32 --block-y 8 \
  --output outputs/block-32x8.ppm
```

### Texture Memory

```bash
./build-cmake/fog_render \
  --backend cuda \
  --density-access texture \
  --output outputs/texture.ppm
```

### Texture Memory with 32 × 8 Blocks

```bash
./build-cmake/fog_render \
  --backend cuda \
  --block-x 32 --block-y 8 \
  --density-access texture \
  --output outputs/texture-32x8.ppm
```

The renderer supports two density-access modes:

- **Global memory:** Reads density values from a linear device-memory buffer.
- **Texture memory:** Uses a CUDA 3D texture for density access.

### 8-bit Density Storage

```bash
./build-cmake/fog_render \
  --backend cuda \
  --density-format u8 \
  --output outputs/u8.ppm
```

`--density-format u8` stores the grid as one byte per voxel instead of a 4-byte float
(a 256³ grid becomes 16 MB instead of 64 MB). Each byte `q` means the density
`q * scale`, with `scale = max density / 255`. The byte is turned into a float right
after it is read, so the trilinear interpolation and ray marching are the same as the
float path. It works with both `--density-access global` and `texture`. The default is
`f32`. Only the CUDA backend accepts `u8`.

The float-to-byte conversion runs on the host when the grid changes. It is reported as
`convert_ms` in the metrics file and is not part of `upload_ms`.

Expected error: rendering the layered scene (720 × 720, 256³, step 0.0125) on the CPU
with the 8-bit values put back into the float grid gives RMSE 4.9e-5 and max abs 5.6e-4
vs the float image. The real CUDA numbers come from `slurm/experiments.sbatch`
(`u8-*` runs) and `scripts/validate.py` (reported, not pass or fail).

### Running the Interactive GUI Viewer

To build and launch the interactive viewer with CUDA support:

```bash
python3 scripts/run_viewer.py --build-cuda --backend cuda
```

The `--build-cuda` flag configures and builds the viewer with CUDA enabled. The `--backend cuda` flag selects the CUDA renderer when launching the application.

To launch the viewer using the preview workload:

```bash
python3 scripts/run_viewer.py --build-cuda --backend cuda --workload preview
```

The preview workload uses a smaller rendering configuration for a more responsive interactive experience.

**Windows.** `nvcc` on Windows only works with the MSVC compiler, so the launcher sets up the
build by itself when `--build-cuda` is given:

- It finds the CUDA Toolkit from `CUDA_PATH`, or the newest folder under
  `C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA`.
- It loads the MSVC x64 environment from Visual Studio 2022 (`vcvars64.bat`, found with `vswhere`).
- It builds with `cl` and Ninja, even if another compiler such as MinGW `g++` is on `PATH`.
- It adds the CUDA `bin\x64` folder (the CUDA runtime DLL) to `PATH` when it starts the viewer.

Requirements: Visual Studio 2022 or Build Tools with **Desktop development with C++**, and the
CUDA Toolkit (`winget install --id Nvidia.CUDA --exact`). RTX 50-series GPUs need CUDA 12.8 or
newer. Tested on Windows 11 with CUDA 13.5, MSVC 14.38 and an RTX 5080 Laptop GPU:

```powershell
python scripts/run_viewer.py --build-openmp --build-cuda --list-backends
```

**Note:** The CUDA build configuration must specify a CUDA architecture. If the launcher does not set one automatically, add the following to its CMake configuration arguments:

```python
if flags.build_cuda:
    configure += ["-DCMAKE_CUDA_ARCHITECTURES=native"]
```

---

## 3. Benchmarking

The renderer supports warmup iterations, repeated timed renders, and JSON metrics output.

### Repeated Benchmark

```bash
./build-cmake/fog_render \
  --backend cuda \
  --block-x 16 --block-y 16 \
  --density-access global \
  --warmup 5 --repeats 30 \
  --metrics outputs/global-16x16.json
```

This performs five untimed warmup renders followed by 30 measured renders. The JSON file records the configuration and timing measurements.

For meaningful comparisons, keep the following parameters consistent:

- Image resolution
- Density volume dimensions
- Ray-marching step size
- Scene and camera
- CUDA block dimensions
- Warmup and repetition counts

When comparing configurations, consider alternating their execution order to reduce potential measurement bias.

---

## 4. FMA Performance and Accuracy Evaluation

We evaluated the effects of enabling and disabling FMA on both CUDA density-access implementations.

### 4.1 Experimental Setup

All four configurations used the same rendering workload:

| Parameter | Value |
|---|---|
| Backend | CUDA |
| Image resolution | 720 × 720 |
| Density volume | 64³ |
| CUDA block dimensions | 16 × 16 |
| Ray-marching step size | 0.025 |
| Warmup iterations | 5 |
| Measured iterations | 30 |
| Density access | Global and texture |
| FMA | Enabled and disabled |

The CPU reference used the same scene, camera, resolution, volume dimensions, and step size, with a single CPU thread.

### 4.2 Performance Results

Median kernel execution times and full-call wall times were measured for each configuration.

| Density access | FMA | Kernel median (ms) | Full-call median (ms) |
|---|---|---:|---:|
| Global | Enabled | 1.312 | 2.124 |
| Global | Disabled | 1.394 | 2.235 |
| Texture | Enabled | 1.331 | 2.153 |
| Texture | Disabled | 1.322 | 2.136 |

**Observations:**

- With global-memory access, enabling FMA improved median kernel execution time by approximately **5.9%**.
- Global-memory full-call time improved by approximately **5.0%** with FMA enabled.
- With texture-memory access, FMA had virtually no performance impact. The measured differences were less than 1%.
- The performance benefit of FMA therefore appears to depend on the density-access implementation.

### 4.3 Numerical Accuracy Results

To measure numerical accuracy, each CUDA configuration was compared against the single-threaded CPU reference using linear floating-point PFM images.

We calculated three error metrics:

- **RMSE (Root Mean Squared Error):** Measures the typical magnitude of numerical differences, with larger errors weighted more heavily.
- **MAE (Mean Absolute Error):** Measures the average absolute difference.
- **Maximum Absolute Error:** Measures the largest individual difference between the images.

| Configuration | RMSE | MAE | Maximum absolute error |
|---|---:|---:|---:|
| Global, FMA enabled | 5.79 × 10⁻⁶ | 2.65 × 10⁻⁸ | 4.37 × 10⁻³ |
| Texture, FMA enabled | 5.79 × 10⁻⁶ | 2.65 × 10⁻⁸ | 4.37 × 10⁻³ |
| Global, FMA disabled | 1.19 × 10⁻⁸ | 4.38 × 10⁻⁹ | 1.79 × 10⁻⁷ |
| Texture, FMA disabled | 1.19 × 10⁻⁸ | 4.38 × 10⁻⁹ | 1.79 × 10⁻⁷ |

**Observations:**

- Disabling FMA reduced RMSE by approximately **487×**.
- Maximum absolute error decreased by approximately **24,400×**.
- MAE decreased by approximately **6×**.
- Global and texture implementations produced identical reported error metrics for each FMA setting.

These results indicate that the numerical differences are primarily associated with floating-point arithmetic behavior rather than the density-access method.

### 4.4 Discussion

FMA combines multiplication and addition into one operation with a single final rounding step. Without FMA, the multiplication and addition are rounded separately.

Consequently, the two implementations can produce different floating-point results even when they evaluate the same mathematical expression.

The CPU reference appears to match the CUDA implementation more closely when FMA is disabled. This explains the substantially smaller numerical errors in the FMA-disabled configurations.

The performance results show a modest benefit from FMA for global-memory access, but little measurable benefit for texture-memory access.

### 4.5 Conclusion

Disabling FMA provides substantially better numerical agreement with the CPU reference, with only a modest performance cost for global-memory access.

For this workload, the FMA-disabled implementation is the better choice when numerical consistency with the CPU renderer is the priority. FMA-enabled execution remains a reasonable option when prioritizing performance, particularly for global-memory density access.

These conclusions apply to the tested rendering configuration; additional scenes, resolutions, and volume sizes would be useful to establish whether the same behavior holds more generally.

