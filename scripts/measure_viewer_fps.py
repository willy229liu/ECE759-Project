#!/usr/bin/env python3
"""Measure the viewer's FPS for every backend in the recording view, at the standard
720 x 720 workload (Comparison: 256^3 grid, step 0.0125).

Usage:
    python scripts/measure_viewer_fps.py <fog_viewer executable> <output folder>

For each run it saves the viewer's --stats JSON, then writes summary.csv with medians.
The first frames of each run are skipped as warm-up.

FPS columns:
- fps_stats_run: 1000 / median frame period. The period includes the image hash that
  --stats adds after each frame, so this is a little lower than a normal run.
- fps_without_hash: 1000 / median frame work time (render, upload, UI, buffer swap).
  This is closer to what the window shows without --stats. With vsync on, the window
  never shows more than the display refresh rate.
"""
import csv
import json
import os
import pathlib
import statistics
import subprocess
import sys

# (backend, workload, frames to run, warm-up frames to skip)
RUNS = [
    ("cuda", "comparison", 600, 60),
    ("openmp", "comparison", 60, 5),
    ("cpu", "comparison", 14, 2),
]

COLUMNS = ["backend", "workload", "width", "height", "volume_size", "step_size", "cpu_threads",
           "frames_used", "render_ms", "render_call_ms", "frame_work_ms", "frame_period_ms",
           "non_render_ms", "fps_stats_run", "fps_without_hash"]


def viewer_environment():
    """On Windows, put the CUDA runtime DLL folder on PATH so the CUDA backend can load."""
    env = dict(os.environ)
    if sys.platform != "win32":
        return env
    folders = []
    if env.get("CUDA_PATH"):
        folders.append(pathlib.Path(env["CUDA_PATH"]))
    install_root = pathlib.Path(r"C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA")
    if install_root.is_dir():
        for folder in sorted(install_root.glob("v*"), reverse=True):
            folders.append(folder)
    for folder in folders:
        dll_folder = folder / "bin" / "x64"
        if dll_folder.is_dir():
            env["PATH"] = str(dll_folder) + os.pathsep + env["PATH"]
            break
    return env


def median_of(frames, key):
    values = []
    for frame in frames:
        values.append(frame[key])
    return statistics.median(values)


def summarize(backend, workload, frames):
    first = frames[0]
    render_call = median_of(frames, "render_call_ms")
    work = median_of(frames, "frame_work_ms")
    period = median_of(frames, "frame_period_ms")
    return {
        "backend": backend,
        "workload": workload,
        "width": first["width"],
        "height": first["height"],
        "volume_size": first["volume_size"],
        "step_size": first["step_size"],
        "cpu_threads": first["cpu_threads"],
        "frames_used": len(frames),
        "render_ms": round(median_of(frames, "render_ms"), 3),
        "render_call_ms": round(render_call, 3),
        "frame_work_ms": round(work, 3),
        "frame_period_ms": round(period, 3),
        "non_render_ms": round(work - render_call, 3),
        "fps_stats_run": round(1000 / period, 2),
        "fps_without_hash": round(1000 / work, 2),
    }


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    executable = str(pathlib.Path(sys.argv[1]).resolve())
    out_dir = pathlib.Path(sys.argv[2])
    out_dir.mkdir(parents=True, exist_ok=True)
    env = viewer_environment()

    rows = []
    for backend, workload, frame_count, skip in RUNS:
        stats_path = out_dir / f"{backend}-{workload}.json"
        command = [executable, "--record", "--backend", backend, "--workload", workload,
                   "--frames", str(frame_count), "--stats", str(stats_path)]
        print(f"[measure] {backend} {workload}: {frame_count} frames...", flush=True)
        subprocess.run(command, env=env, check=True, stdout=subprocess.DEVNULL)
        with open(stats_path) as file:
            data = json.load(file)
        row = summarize(backend, workload, data["frames"][skip:])
        rows.append(row)
        print(f"          render {row['render_ms']} ms, "
              f"{row['fps_without_hash']} FPS without hash", flush=True)

    with open(out_dir / "summary.csv", "w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=COLUMNS)
        writer.writeheader()
        for row in rows:
            writer.writerow(row)
    print(f"[measure] wrote {out_dir / 'summary.csv'}")


if __name__ == "__main__":
    main()
