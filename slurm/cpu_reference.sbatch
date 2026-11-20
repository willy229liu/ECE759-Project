#!/usr/bin/env bash
#SBATCH --job-name=fog-cpu
#SBATCH --partition=instruction
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=1
#SBATCH --mem=2G
#SBATCH --time=00:15:00
#SBATCH --output=fog-cpu-%j.out

set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit this script from the project root}"

# Try to load a newer compiler on Euler. If the module name does not exist, keep going.
if command -v module >/dev/null 2>&1; then
  module load gcc 2>/dev/null || echo "no gcc module, using system compiler"
fi
mkdir -p outputs
build="build-slurm/${SLURM_JOB_ID}/cpu"
compiler="${CXX:-c++}"
make BUILD="$build" CXX="$compiler"
uname -a
"$compiler" --version
if command -v lscpu >/dev/null 2>&1; then lscpu; fi

srun --cpu-bind=cores "$build/fog_render" \
  --backend cpu --scene layered --camera angled --no-ground --background 0.02 \
  --width 720 --height 720 --volume-size 256 --step-size 0.0125 \
  --warmup 1 --repeats 5 \
  --output "outputs/cpu-${SLURM_JOB_ID}.png" \
  --linear-output "outputs/cpu-${SLURM_JOB_ID}.pfm" \
  --metrics "outputs/cpu-${SLURM_JOB_ID}.json"
