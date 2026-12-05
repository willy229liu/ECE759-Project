#!/usr/bin/env bash
#SBATCH --job-name=fog-nsight
#SBATCH --partition=instruction
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=4
#SBATCH --gres=gpu:1
#SBATCH --mem=16G
#SBATCH --time=00:30:00
#SBATCH --output=fog-nsight-%j.out

# Profile the CUDA kernel with Nsight Compute (ncu) on the standard workload.
# Submit from the project root:  sbatch slurm/nsight.sbatch
# Results: outputs/nsight-<job id>/<name>.ncu-rep and <name>.csv
set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit this script from the project root}"

if command -v module >/dev/null 2>&1; then
  module load gcc 2>/dev/null || echo "no gcc module, using system compiler"
  module load nvidia/cuda
fi

build="build-slurm/${SLURM_JOB_ID}/main"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DFOG_BUILD_VIEWER=OFF \
  -DFOG_ENABLE_OPENMP=ON -DFOG_ENABLE_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=native
cmake --build "$build" --target fog_render --parallel

out="outputs/nsight-${SLURM_JOB_ID}"
mkdir -p "$out"
nvidia-smi
ncu --version

exe="$build/fog_render"
standard=(--scene layered --camera angled --no-ground --background 0.02
          --width 720 --height 720 --volume-size 256 --step-size 0.0125)

# profile <name> <fog_render arguments...>
# One warmup render, then ncu profiles the second kernel launch.
profile() {
  local name="$1"
  shift
  echo "== $name"
  ncu --set full --kernel-name regex:render_ --launch-skip 1 --launch-count 1 \
    --export "$out/$name" --force-overwrite \
    "$exe" "${standard[@]}" --backend cuda --warmup 1 --repeats 1 "$@" \
    --output "$out/$name.ppm"
  ncu --import "$out/$name.ncu-rep" --page details --csv > "$out/$name.csv"
}

profile global-f32-16x8  --density-access global  --block-x 16 --block-y 8
profile global-f32-32x32 --density-access global  --block-x 32 --block-y 32
profile texture-f32-16x8 --density-access texture --block-x 16 --block-y 8
profile global-u8-16x8   --density-access global  --block-x 16 --block-y 8 --density-format u8
