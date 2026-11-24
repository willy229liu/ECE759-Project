#!/usr/bin/env bash
#SBATCH --job-name=fog-bench
#SBATCH --partition=instruction
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=1
#SBATCH --mem=2G
#SBATCH --time=00:30:00
#SBATCH --output=fog-bench-%j.out

set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit this script from the project root}"

backend="${1:-cpu}"
if (( $# )); then shift; fi
openmp=OFF
cuda=OFF
case "$backend" in
  cpu) ;;
  openmp) openmp=ON ;;
  cuda) cuda=ON ;;
  *) echo "Usage: sbatch slurm/benchmark.sbatch cpu|openmp|cuda [fog_render arguments]" >&2; exit 2 ;;
esac

build="build-slurm/${SLURM_JOB_ID}/$backend"
# Compile CUDA for the GPU of this node.
cuda_arch=()
if [[ "$cuda" == ON ]]; then
  cuda_arch=(-DCMAKE_CUDA_ARCHITECTURES=native)
  module load nvidia/cuda
fi
output="outputs/bench-${SLURM_JOB_ID}-$backend"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_OPENMP="$openmp" -DFOG_ENABLE_CUDA="$cuda" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "${cuda_arch[@]}"
cmake --build "$build" --target fog_render
uname -a
if command -v lscpu >/dev/null 2>&1; then lscpu; fi
if [[ "$backend" == cuda ]]; then
  nvidia-smi
  cuda_compiler="$(sed -n 's/^CMAKE_CUDA_COMPILER:[^=]*=//p' "$build/CMakeCache.txt")"
  "$cuda_compiler" --version
fi
"$build/fog_render" --list-backends

# Retain build provenance next to each run's metrics.
mkdir -p outputs
cp "$build/CMakeCache.txt" "$output-cmake.txt"
if [[ -f "$build/compile_commands.json" ]]; then
  cp "$build/compile_commands.json" "$output-compile.json"
fi
srun --cpu-bind=cores "$build/fog_render" \
  --scene layered --camera angled --no-ground --background 0.02 \
  --width 720 --height 720 --volume-size 256 --step-size 0.0125 \
  --warmup 3 --repeats 30 "$@" --backend "$backend" \
  --output "$output.ppm" --linear-output "$output.pfm" --metrics "$output.json"
