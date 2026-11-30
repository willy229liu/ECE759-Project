#!/usr/bin/env python3
"""Make the presentation charts from runs of slurm/experiments.sbatch.

    python3 scripts/make_presentation_figures.py <new run> <old run> <output folder>
    python3 scripts/make_presentation_figures.py results/exp-135477 results/exp-128810 presentation

The old run (before the grid was cached on the GPU) is only used for the "Before" bar
in the CUDA time chart. Every other chart uses the new run.

Needs matplotlib.
"""
import csv
import pathlib
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

BLUE = "#2a78d6"
ORANGE = "#eb6834"
AQUA = "#1baf7a"
TEXT = "#0b0b0b"
TEXT2 = "#52514e"
GRID = "#e4e3df"

plt.rcParams["font.size"] = 13
plt.rcParams["axes.edgecolor"] = GRID
plt.rcParams["axes.labelcolor"] = TEXT2
plt.rcParams["xtick.color"] = TEXT2
plt.rcParams["ytick.color"] = TEXT2
plt.rcParams["axes.spines.top"] = False
plt.rcParams["axes.spines.right"] = False
plt.rcParams["axes.titlesize"] = 15
plt.rcParams["axes.titleweight"] = "bold"
plt.rcParams["axes.titlecolor"] = TEXT
plt.rcParams["axes.titlelocation"] = "left"


def load(folder):
    rows = {}
    with open(folder / "summary.csv") as file:
        for row in csv.DictReader(file):
            rows[row["name"]] = row
    return rows


def number(row, key):
    return float(row[key])


def grid_on(ax, axis):
    ax.grid(axis=axis, color=GRID, linewidth=1)
    ax.set_axisbelow(True)


def save(fig, path):
    fig.tight_layout()
    fig.savefig(path, dpi=200)
    plt.close(fig)
    print("wrote", path)


def thread_scaling(rows, out):
    threads = [1, 2, 4, 8, 16]
    serial = number(rows["omp-serial"], "render_ms")
    speedup = []
    for t in threads:
        speedup.append(serial / number(rows[f"omp-t{t}"], "render_ms"))

    fig, ax = plt.subplots(figsize=(8, 5))
    ax.plot([1, 8], [1, 8], color=TEXT2, linewidth=1.5, linestyle="--", label="ideal (linear)")
    ax.plot(threads, speedup, color=BLUE, linewidth=2, marker="o", markersize=8, label="measured")
    for t, s in zip(threads, speedup):
        if t == 1:
            ax.annotate(f"{s:.2f}x", (t, s), textcoords="offset points", xytext=(10, -4),
                        ha="left", color=TEXT, fontsize=11)
        else:
            ax.annotate(f"{s:.2f}x", (t, s), textcoords="offset points", xytext=(-8, 10),
                        ha="right", color=TEXT, fontsize=11)
    ax.legend(frameon=False, loc="upper left")
    ax.axvline(8, color=GRID, linewidth=1)
    ax.text(8.3, 1.3, "8 physical cores\n16 = 2 hardware\nthreads per core", color=TEXT2, fontsize=10)
    ax.set_xticks(threads)
    ax.set_xlabel("OpenMP threads")
    ax.set_ylabel("Speedup vs serial")
    ax.set_title("OpenMP scales almost perfectly up to 8 cores")
    ax.set_ylim(0, 12)
    grid_on(ax, "y")
    save(fig, out / "1_openmp_scaling.png")


def backend_comparison(rows, out):
    serial = number(rows["omp-serial"], "render_ms")
    omp = number(rows["omp-t8"], "render_ms")
    omp16 = number(rows["omp-t16"], "render_ms")
    cuda_kernel = number(rows["blocks-global-16x8"], "kernel_ms")
    cuda_wall = number(rows["blocks-global-16x8"], "wall_ms")

    labels = ["Serial CPU", "OpenMP 8 threads", "OpenMP 16 threads",
              "CUDA (full call)", "CUDA (kernel only)"]
    values = [serial, omp, omp16, cuda_wall, cuda_kernel]
    colors = [BLUE, ORANGE, ORANGE, AQUA, AQUA]

    fig, ax = plt.subplots(figsize=(9, 4.8))
    y = list(range(len(labels)))
    ax.barh(y, values, color=colors, height=0.6)
    ax.set_xscale("log")
    ax.set_yticks(y)
    ax.set_yticklabels(labels)
    ax.invert_yaxis()
    for i, v in enumerate(values):
        ax.text(v * 1.12, i, f"{v:,.1f} ms  ({serial / v:,.0f}x)", va="center", color=TEXT, fontsize=11)
    ax.set_xlim(1, 40000)
    ax.set_xlabel("Render time per frame (ms, log scale)")
    ax.set_title("Same workload: 720 x 720 image, 256³ grid, step 0.0125")
    grid_on(ax, "x")
    save(fig, out / "2_backend_comparison.png")


def block_sizes(rows, out):
    blocks = ["8x8", "16x8", "16x16", "32x4", "32x8", "32x32"]
    global_ms = []
    texture_ms = []
    for b in blocks:
        global_ms.append(number(rows[f"blocks-global-{b}"], "kernel_ms"))
        texture_ms.append(number(rows[f"blocks-texture-{b}"], "kernel_ms"))

    fig, ax = plt.subplots(figsize=(9, 5))
    width = 0.38
    x = list(range(len(blocks)))
    left = [i - width / 2 - 0.01 for i in x]
    right = [i + width / 2 + 0.01 for i in x]
    ax.bar(left, global_ms, width, color=BLUE, label="global memory")
    ax.bar(right, texture_ms, width, color=ORANGE, label="texture memory")
    for i in x:
        ax.text(left[i], global_ms[i] + 0.03, f"{global_ms[i]:.2f}", ha="center", fontsize=10, color=TEXT)
        ax.text(right[i], texture_ms[i] + 0.03, f"{texture_ms[i]:.2f}", ha="center", fontsize=10, color=TEXT)
    ax.set_xticks(x)
    ax.set_xticklabels(blocks)
    ax.set_xlabel("Thread block size (x by y)")
    ax.set_ylabel("Kernel time (ms)")
    ax.set_ylim(0, 3)
    ax.set_title("CUDA: block size and density memory path")
    ax.legend(frameon=False, loc="upper left")
    grid_on(ax, "y")
    save(fig, out / "3_cuda_block_size.png")


def middle(rows, prefix, key):
    # Median of the three repeated runs prefix-1, prefix-2, prefix-3.
    values = []
    for i in [1, 2, 3]:
        values.append(number(rows[f"{prefix}-{i}"], key))
    values.sort()
    return values[1]


def cuda_breakdown(rows, old_rows, out):
    # Before: the old run uploaded the grid every frame. Now: the grid stays on the GPU.
    picks = [(old_rows["blocks-global-16x16"], "Before: float,\nupload every frame"),
             (rows["blocks-global-16x16"], "Now: float,\ngrid kept on GPU"),
             (rows["u8-global-16x16"], "Now: 8-bit,\ngrid kept on GPU")]
    labels = []
    upload = []
    kernel = []
    download = []
    for row, label in picks:
        labels.append(label)
        upload.append(number(row, "upload_ms"))
        kernel.append(number(row, "kernel_ms"))
        download.append(number(row, "download_ms"))

    fig, ax = plt.subplots(figsize=(9, 4.6))
    y = list(range(len(labels)))
    gap = 0.03
    ax.barh(y, upload, color=BLUE, height=0.6, label="density upload (CPU → GPU)")
    starts = []
    for u in upload:
        starts.append(u + gap)
    ax.barh(y, kernel, left=starts, color=ORANGE, height=0.6, label="kernel")
    starts2 = []
    for s, k in zip(starts, kernel):
        starts2.append(s + k + gap)
    ax.barh(y, download, left=starts2, color=AQUA, height=0.6, label="image download (GPU → CPU)")
    for i in y:
        total = upload[i] + kernel[i] + download[i]
        ax.text(starts2[i] + download[i] + 0.1, i, f"{total:.2f} ms", va="center", fontsize=11, color=TEXT)
    ax.set_yticks(y)
    ax.set_yticklabels(labels)
    ax.invert_yaxis()
    ax.set_xlim(0, 7)
    ax.set_xlabel("Time per frame (ms, medians)")
    ax.set_title("CUDA per frame: 720², 256³ grid, 16x16 blocks")
    ax.legend(frameon=False, loc="lower right", fontsize=11)
    f32_first = middle(rows, "upload-f32-global", "upload_first_ms")
    u8_first = middle(rows, "upload-u8-global", "upload_first_ms")
    ax.text(0.99, 0.55, f"One-time first upload: float {f32_first:.2f} ms, 8-bit {u8_first:.2f} ms",
            transform=ax.transAxes, ha="right", va="center", fontsize=11, color=TEXT2)
    grid_on(ax, "x")
    save(fig, out / "4_cuda_time_breakdown.png")


def problem_size(rows, out):
    workloads = [("720", "0.025"), ("720", "0.0125"), ("1440", "0.025"), ("1440", "0.0125")]
    labels = ["720², step 0.025", "720², step 0.0125", "1440², step 0.025", "1440², step 0.0125"]
    series = [("serial", "Serial CPU", BLUE), ("omp8", "OpenMP 8 threads", ORANGE),
              ("cuda", "CUDA 16x16 kernel", AQUA)]

    fig, ax = plt.subplots(figsize=(9, 5))
    x = list(range(len(workloads)))
    for kind, label, color in series:
        values = []
        for size, step in workloads:
            values.append(number(rows[f"size-{kind}-{size}-v256-s{step}"], "render_ms"))
        ax.plot(x, values, color=color, linewidth=2, marker="o", markersize=8, label=label)
        for i, v in enumerate(values):
            ax.annotate(f"{v:,.0f}" if v >= 10 else f"{v:.1f}", (i, v), textcoords="offset points",
                        xytext=(0, 9), ha="center", fontsize=10, color=TEXT)
    ax.set_yscale("log")
    ax.set_ylim(0.5, 30000)
    ax.set_xticks(x)
    ax.set_xticklabels(labels)
    ax.set_ylabel("Render time (ms, log scale)")
    ax.set_title("Time grows with pixels x samples (256³ grid)")
    ax.legend(frameon=False, loc="upper left", ncol=3, fontsize=11)
    grid_on(ax, "y")
    save(fig, out / "5_problem_size.png")


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    folder = pathlib.Path(sys.argv[1])
    old_folder = pathlib.Path(sys.argv[2])
    out = pathlib.Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    rows = load(folder)
    old_rows = load(old_folder)
    thread_scaling(rows, out)
    backend_comparison(rows, out)
    block_sizes(rows, out)
    cuda_breakdown(rows, old_rows, out)
    problem_size(rows, out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
