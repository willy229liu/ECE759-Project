#!/usr/bin/env bash
#SBATCH --job-name=fog-omp-scaling
#SBATCH --partition=instruction
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=8
#SBATCH --mem=4G
#SBATCH --time=00:30:00
#SBATCH --output=fog-omp-scaling-%j.out

# OpenMP thread scaling in one allocation: one build, the serial baseline, then each thread count.
# Every OpenMP image must match the serial image exactly. Submit from the project root:
#   sbatch slurm/openmp_scaling.sbatch                                  # 720 x 720, threads 1,2,4,8
#   sbatch slurm/openmp_scaling.sbatch -- --width 1440 --height 1440    # 1440 x 1440
#   sbatch --cpus-per-task=16 slurm/openmp_scaling.sbatch --threads 1,2,4,8,16
# Arguments go to scripts/thread_scaling.py; arguments after "--" go to fog_render.
set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit this script from the project root}"

if command -v module >/dev/null 2>&1; then
  module load gcc 2>/dev/null || echo "no gcc module, using system compiler"
fi

build="build-slurm/${SLURM_JOB_ID}/openmp"
output="outputs/scaling-${SLURM_JOB_ID}"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_OPENMP=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build "$build" --target fog_render --parallel
uname -a
if command -v lscpu >/dev/null 2>&1; then lscpu; fi
"$build/fog_render" --list-backends

# Retain build provenance next to the metrics.
mkdir -p "$output"
cp "$build/CMakeCache.txt" "$output/cmake.txt"
if [[ -f "$build/compile_commands.json" ]]; then
  cp "$build/compile_commands.json" "$output/compile.json"
fi

# Keep one OpenMP thread on each allocated core for the whole run, and log the CPUs the step may use.
export OMP_PROC_BIND=close OMP_PLACES=cores
srun --cpu-bind=cores bash -c 'grep Cpus_allowed_list /proc/self/status; exec python3 scripts/thread_scaling.py "$@"' \
  thread_scaling --exe "$build/fog_render" --out "$output" "$@"
