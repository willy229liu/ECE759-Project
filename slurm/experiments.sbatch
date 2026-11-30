#!/usr/bin/env bash
#SBATCH --job-name=fog-experiments
#SBATCH --partition=instruction
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=16
#SBATCH --gres=gpu:1
#SBATCH --mem=16G
#SBATCH --time=00:40:00
#SBATCH --output=fog-experiments-%j.out

# All report experiments in one allocation, so every number comes from the same node.
# 16 Slurm CPUs = 8 physical cores (2 hardware threads per core on Euler).
# Submit from the project root:  sbatch slurm/experiments.sbatch
# Results: outputs/exp-<job id>/, summary in outputs/exp-<job id>/summary.csv
set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit this script from the project root}"

if command -v module >/dev/null 2>&1; then
  module load gcc 2>/dev/null || echo "no gcc module, using system compiler"
  module load nvidia/cuda
fi

# Two builds: the normal one, and one with CUDA FMA turned off.
main_build="build-slurm/${SLURM_JOB_ID}/main"
fma_off_build="build-slurm/${SLURM_JOB_ID}/fma-off"
cmake -S . -B "$main_build" -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_OPENMP=ON -DFOG_ENABLE_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=native
cmake --build "$main_build" --target fog_render --parallel
cmake -S . -B "$fma_off_build" -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_OPENMP=ON -DFOG_ENABLE_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=native \
  -DCMAKE_CUDA_FLAGS="--fmad=false"
cmake --build "$fma_off_build" --target fog_render --parallel

out="outputs/exp-${SLURM_JOB_ID}"
mkdir -p "$out"
cp "$main_build/CMakeCache.txt" "$out/cmake-main.txt"
cp "$fma_off_build/CMakeCache.txt" "$out/cmake-fma-off.txt"
uname -a
lscpu
nvidia-smi
nvcc --version
grep Cpus_allowed_list /proc/self/status

# One OpenMP thread per core first; 16 threads then uses both hardware threads of each core.
export OMP_PROC_BIND=close OMP_PLACES=cores

base=(--scene layered --camera angled --no-ground --background 0.02)

# run <name> <exe> <fog_render arguments...>
run() {
  local name="$1" exe="$2"
  shift 2
  echo "== $name"
  srun --cpu-bind=none "$exe" "${base[@]}" "$@" \
    --output "$out/$name.ppm" --linear-output "$out/$name.pfm" --metrics "$out/$name.json"
}

main="$main_build/fog_render"
fma_off="$fma_off_build/fog_render"
standard=(--width 720 --height 720 --volume-size 256 --step-size 0.0125)

# 1. OpenMP thread scaling (720 x 720, 256^3, step 0.0125).
run omp-serial "$main" "${standard[@]}" --backend cpu --warmup 1 --repeats 5
for threads in 1 2 4 8 16; do
  run "omp-t$threads" "$main" "${standard[@]}" --backend openmp --threads "$threads" --warmup 1 --repeats 10
done

# 2. CUDA block size and density access (same workload).
for access in global texture; do
  for block in 8x8 16x8 16x16 32x4 32x8 32x32; do
    bx="${block%x*}"
    by="${block#*x}"
    run "blocks-$access-$block" "$main" "${standard[@]}" --backend cuda \
      --block-x "$bx" --block-y "$by" --density-access "$access" --warmup 5 --repeats 30
  done
done

# 3. CUDA FMA off (FMA on is in group 2, 16x16).
for access in global texture; do
  run "fmaoff-$access-16x16" "$fma_off" "${standard[@]}" --backend cuda \
    --block-x 16 --block-y 16 --density-access "$access" --warmup 5 --repeats 30
done

# 4. 8-bit (u8) density storage vs float (f32), same workload, 16x16 blocks.
#    Warm runs: kernel time and image error vs serial.
for access in global texture; do
  run "u8-$access-16x16" "$main" "${standard[@]}" --backend cuda \
    --block-x 16 --block-y 16 --density-access "$access" --density-format u8 --warmup 5 --repeats 30
done
#    Cold runs (no warmup): the grid is cached on the GPU after the first render,
#    so only the first sample shows the real upload time (upload_first_ms).
for format in f32 u8; do
  for access in global texture; do
    for i in 1 2 3; do
      run "upload-$format-$access-$i" "$main" "${standard[@]}" --backend cuda \
        --block-x 16 --block-y 16 --density-access "$access" --density-format "$format" --warmup 0 --repeats 1
    done
  done
done

# 5. Problem size: image, grid and step for serial, OpenMP 8 threads and CUDA 16x16 global.
for size in 720 1440; do
  for volume in 64 128 256; do
    for step in 0.0125 0.025; do
      work=(--width "$size" --height "$size" --volume-size "$volume" --step-size "$step")
      tag="$size-v$volume-s$step"
      run "size-serial-$tag" "$main" "${work[@]}" --backend cpu --warmup 1 --repeats 3
      run "size-omp8-$tag" "$main" "${work[@]}" --backend openmp --threads 8 --warmup 1 --repeats 10
      run "size-cuda-$tag" "$main" "${work[@]}" --backend cuda --block-x 16 --block-y 16 \
        --density-access global --warmup 5 --repeats 30
    done
  done
done

python3 scripts/summarize_experiments.py "$out"

# The PFM files are large (25 MB at 1440 x 1440). Keep only the serial references.
for file in "$out"/*.pfm; do
  case "$(basename "$file")" in
    omp-serial.pfm|size-serial-*) ;;
    *) rm "$file" ;;
  esac
done
