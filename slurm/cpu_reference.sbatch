#!/usr/bin/env bash
#SBATCH --job-name=fog-cpu
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=1
#SBATCH --mem=2G
#SBATCH --time=00:15:00
#SBATCH --output=fog-cpu-%j.out

set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit this script from the project root}"

# Load your site's C++ compiler module before submission if it is not on PATH.
# Add the account/partition flags required by your Euler allocation when submitting.
build="build-slurm/${SLURM_JOB_ID}/cpu"
compiler="${CXX:-c++}"
make BUILD="$build" CXX="$compiler"
uname -a
"$compiler" --version
if command -v lscpu >/dev/null 2>&1; then lscpu; fi

srun --cpu-bind=cores "$build/fog_render" \
  --backend cpu --width 640 --height 360 --volume-size 256 --step-size 0.025 \
  --warmup 1 --repeats 5 \
  --output "outputs/cpu-${SLURM_JOB_ID}.ppm" \
  --linear-output "outputs/cpu-${SLURM_JOB_ID}.pfm" \
  --metrics "outputs/cpu-${SLURM_JOB_ID}.json"
