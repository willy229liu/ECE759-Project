#!/usr/bin/env bash
#SBATCH --job-name=fog-validate
#SBATCH --partition=instruction
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=8
#SBATCH --gres=gpu:1
#SBATCH --mem=8G
#SBATCH --time=00:30:00
#SBATCH --output=fog-validate-%j.out

# Euler check: serial, OpenMP and CUDA must all be built, and must match the serial image.
# Submit from the project root:  sbatch slurm/validate.sbatch
# Extra arguments go to scripts/validate.py, for example:  sbatch slurm/validate.sbatch --full
set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit this script from the project root}"

if command -v module >/dev/null 2>&1; then
  module load gcc 2>/dev/null || echo "no gcc module, using system compiler"
  # Load your CUDA module here if nvcc is not on PATH, for example: module load nvidia/cuda
fi

build="build-slurm/${SLURM_JOB_ID}/validate"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_OPENMP=ON -DFOG_ENABLE_CUDA=ON
cmake --build "$build" --target fog_render --parallel
nvidia-smi
"$build/fog_render" --list-backends

# --require makes a missing OpenMP or CUDA backend a failure instead of a skip.
python3 scripts/validate.py --exe "$build/fog_render" --require openmp,cuda \
  --threads 1,2,4,8 "$@"
