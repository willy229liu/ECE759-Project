#!/usr/bin/env python3
"""Summarize one run of slurm/experiments.sbatch into summary.csv and print the tables.

    python3 scripts/summarize_experiments.py outputs/exp-<job id>

Each image is compared with the serial image of the same size, grid and step.
Only the Python standard library is needed.
"""
import csv
import importlib.util
import json
import pathlib
import statistics
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("compare_pfm", ROOT / "scripts" / "compare_pfm.py")
compare_pfm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compare_pfm)

COLUMNS = ["name", "backend", "threads", "block", "access", "cuda_fma", "width", "volume", "step",
           "render_ms", "kernel_ms", "upload_ms", "download_ms", "wall_ms", "wall_no_upload_ms",
           "speedup_vs_serial", "rmse", "max_abs"]


def median_of(samples, key):
    values = []
    for sample in samples:
        if key in sample:
            values.append(sample[key])
    if not values:
        return ""
    return statistics.median(values)


def workload(metrics):
    return (metrics["width"], metrics["height"], metrics["volume_size"], round(metrics["step_size"], 6))


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    folder = pathlib.Path(sys.argv[1])

    runs = []
    for path in sorted(folder.glob("*.json")):
        metrics = json.loads(path.read_text())
        if "samples" in metrics:
            runs.append((path.stem, metrics))

    # Serial reference for each workload: its time and its image.
    serial_time = {}
    serial_image = {}
    for name, metrics in runs:
        if metrics["backend"] == "cpu":
            serial_time[workload(metrics)] = metrics["render_median_ms"]
            serial_image[workload(metrics)] = folder / f"{name}.pfm"

    rows = []
    for name, metrics in runs:
        key = workload(metrics)
        row = {
            "name": name,
            "backend": metrics["backend"],
            "threads": metrics.get("cpu_threads", ""),
            "block": "",
            "access": "",
            "cuda_fma": "",
            "width": metrics["width"],
            "volume": metrics["volume_size"],
            "step": round(metrics["step_size"], 6),
            "render_ms": metrics["render_median_ms"],
            "kernel_ms": median_of(metrics["samples"], "kernel_ms"),
            "upload_ms": median_of(metrics["samples"], "upload_ms"),
            "download_ms": median_of(metrics["samples"], "download_ms"),
            "wall_ms": metrics["call_wall_median_ms"],
            "wall_no_upload_ms": metrics.get("call_wall_no_upload_median_ms", ""),
            "speedup_vs_serial": "",
            "rmse": "",
            "max_abs": "",
        }
        if metrics["backend"] == "cuda":
            row["threads"] = ""
            row["block"] = f"{metrics['block_x']}x{metrics['block_y']}"
            row["access"] = metrics["density_access"]
            if name.startswith("fmaoff"):
                row["cuda_fma"] = "off"
            else:
                row["cuda_fma"] = "on"
        if key in serial_time:
            row["speedup_vs_serial"] = serial_time[key] / metrics["render_median_ms"]
        image = folder / f"{name}.pfm"
        if key in serial_image and image.exists():
            rmse, worst, _ = compare_pfm.compare(serial_image[key], image)
            row["rmse"] = rmse
            row["max_abs"] = worst
        rows.append(row)

    with open(folder / "summary.csv", "w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=COLUMNS)
        writer.writeheader()
        for row in rows:
            writer.writerow(row)

    for row in rows:
        parts = []
        for column in COLUMNS:
            value = row[column]
            if isinstance(value, float):
                value = f"{value:.4g}"
            parts.append(f"{column}={value}")
        print(" ".join(parts))
    print(f"\nWrote {folder / 'summary.csv'} ({len(rows)} runs)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
