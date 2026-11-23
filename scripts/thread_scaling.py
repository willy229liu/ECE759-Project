#!/usr/bin/env python3
"""Time the OpenMP renderer across thread counts against the serial CPU baseline.

All runs use one build and one workload. Every OpenMP image must match the serial image
exactly, and every run must report the thread count it requested.

Local use:
    python3 scripts/thread_scaling.py --exe build-omp/fog_render --threads 1,2,4,8

Euler use (one allocation, one build):
    sbatch slurm/openmp_scaling.sbatch

fog_render arguments after "--" are appended to the default workload and override it:
    python3 scripts/thread_scaling.py --exe build-omp/fog_render -- --width 1440 --height 1440

Writes the raw per-run metrics plus summary.csv and summary.json to --out.
Speedup and efficiency use call_wall_median_ms, the same boundary for serial and OpenMP.
Only the Python standard library is needed.
"""
import argparse
import csv
import importlib.util
import json
import os
import pathlib
import platform
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("compare_pfm", ROOT / "scripts" / "compare_pfm.py")
compare_pfm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compare_pfm)

# Same default workload as slurm/benchmark.sbatch.
WORKLOAD = ["--scene", "layered", "--camera", "angled", "--no-ground", "--background", "0.02",
            "--width", "720", "--height", "720", "--volume-size", "256", "--step-size", "0.0125"]
FIELDS = ["backend", "requested_threads", "cpu_threads", "render_median_ms", "render_iqr_ms",
          "call_wall_median_ms", "call_wall_iqr_ms", "speedup", "efficiency", "matches_serial"]


def render(exe, out, tag, args):
    paths = {kind: out / f"{tag}.{kind}" for kind in ("ppm", "pfm", "json")}
    command = [str(exe), *args, "--output", str(paths["ppm"]), "--linear-output", str(paths["pfm"]),
               "--metrics", str(paths["json"])]
    print("  " + tag, flush=True)
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(f"{' '.join(command)}\n{result.stderr.strip()}")
    return paths["pfm"], json.loads(paths["json"].read_text())


def environment(exe, metrics):
    cpu_model = platform.processor()
    try:
        with open("/proc/cpuinfo") as cpuinfo:
            cpu_model = next(line.split(":", 1)[1].strip() for line in cpuinfo if line.startswith("model name"))
    except (OSError, StopIteration):
        pass
    usable = len(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else os.cpu_count()
    variables = {key: value for key, value in sorted(os.environ.items())
                 if key.startswith("OMP_") or key in ("SLURM_JOB_ID", "SLURM_CPUS_PER_TASK",
                                                      "SLURM_JOB_NODELIST", "SLURM_CPU_BIND")}
    return {"platform": platform.platform(), "cpu_model": cpu_model, "logical_cpus": os.cpu_count(),
            "usable_cpus": usable, "compiler": metrics["compiler"], "executable": str(exe),
            "environment": variables}


def main():
    argv = sys.argv[1:]
    split = argv.index("--") if "--" in argv else len(argv)
    extra = argv[split + 1:]
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=pathlib.Path, required=True, help="fog_render built with OpenMP")
    parser.add_argument("--threads", default="1,2,4,8", help="comma list of OpenMP thread requests")
    parser.add_argument("--warmup", type=int, default=3)
    parser.add_argument("--repeats", type=int, default=30)
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "outputs" / "scaling")
    args = parser.parse_args(argv[:split])
    try:
        counts = [int(value) for value in args.threads.split(",") if value]
    except ValueError:
        parser.error("--threads must be a comma list of positive integers")
    if not counts or min(counts) < 1:
        parser.error("--threads must be a comma list of positive integers")
    if not args.exe.is_file():
        parser.error(f"{args.exe} not found. Build with -DFOG_ENABLE_OPENMP=ON first.")
    listing = subprocess.run([str(args.exe), "--list-backends"], capture_output=True, text=True, check=True).stdout
    if "openmp: OpenMP CPU renderer [available]" not in listing:
        parser.error(f"OpenMP is not available in {args.exe}. Build with -DFOG_ENABLE_OPENMP=ON.")

    args.out.mkdir(parents=True, exist_ok=True)
    workload = WORKLOAD + extra
    timing = ["--warmup", str(args.warmup), "--repeats", str(args.repeats)]
    print(f"Workload: {' '.join(workload)} | warmup {args.warmup}, repeats {args.repeats}", flush=True)
    reference, serial = render(args.exe, args.out, "cpu", [*workload, *timing, "--backend", "cpu"])
    baseline = serial["call_wall_median_ms"]
    rows = [{"backend": "cpu", "requested_threads": 1, "cpu_threads": serial["cpu_threads"],
             "render_median_ms": serial["render_median_ms"], "render_iqr_ms": serial["render_iqr_ms"],
             "call_wall_median_ms": baseline, "call_wall_iqr_ms": serial["call_wall_iqr_ms"],
             "speedup": 1.0, "efficiency": 1.0, "matches_serial": "reference"}]
    problems = []
    for count in counts:
        pfm, info = render(args.exe, args.out, f"openmp-{count}",
                           [*workload, *timing, "--backend", "openmp", "--threads", str(count)])
        rmse, worst, where = compare_pfm.compare(reference, pfm)
        exact = rmse == 0 and worst == 0
        if not exact:
            problems.append(f"openmp {count} threads differs from serial: RMSE {rmse:.3g}, max abs {worst:.3g} at {where}")
        threads = info["cpu_threads"]
        if threads != count or any(sample["cpu_threads"] != count for sample in info["samples"]):
            problems.append(f"openmp {count} threads: metrics report {threads} threads")
        speedup = baseline / info["call_wall_median_ms"]
        rows.append({"backend": "openmp", "requested_threads": count, "cpu_threads": threads,
                     "render_median_ms": info["render_median_ms"], "render_iqr_ms": info["render_iqr_ms"],
                     "call_wall_median_ms": info["call_wall_median_ms"], "call_wall_iqr_ms": info["call_wall_iqr_ms"],
                     "speedup": speedup, "efficiency": speedup / threads,
                     "matches_serial": "exact" if exact else f"RMSE {rmse:.3g}"})

    env = environment(args.exe, serial)
    with (args.out / "summary.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=FIELDS)
        writer.writeheader()
        writer.writerows(rows)
    (args.out / "summary.json").write_text(json.dumps(
        {"workload": workload, "warmup": args.warmup, "repeats": args.repeats, **env,
         "rows": rows, "problems": problems}, indent=2) + "\n")

    print(f"\n{env['cpu_model']} | {env['usable_cpus']} usable of {env['logical_cpus']} logical CPUs | {env['compiler']}")
    for key, value in env["environment"].items():
        print(f"{key}={value}")
    print(f"\n{'backend':8} {'threads':>7} {'render ms':>10} {'IQR':>7} {'wall ms':>10} {'IQR':>7}"
          f" {'speedup':>8} {'eff.':>6}  image")
    for row in rows:
        print(f"{row['backend']:8} {row['cpu_threads']:>7} {row['render_median_ms']:>10.1f} {row['render_iqr_ms']:>7.1f}"
              f" {row['call_wall_median_ms']:>10.1f} {row['call_wall_iqr_ms']:>7.1f} {row['speedup']:>8.2f}"
              f" {row['efficiency']:>6.0%}  {row['matches_serial']}")
    if max(counts) > env["usable_cpus"]:
        print(f"\nNote: some thread requests exceed the {env['usable_cpus']} CPUs available to this process.")
    print(f"\nRaw metrics and summary: {args.out}")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
