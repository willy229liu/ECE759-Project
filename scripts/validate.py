#!/usr/bin/env python3
"""Check that every renderer backend gives the same image as the serial CPU reference.

Local use (Mac or Linux laptop, no GPU). Backends that are not built are skipped:
    python3 scripts/validate.py --exe build/fog_render

Euler use (OpenMP and CUDA must be built, otherwise the run fails):
    sbatch slurm/validate.sbatch

Only the Python standard library is needed.
"""
import argparse
import importlib.util
import json
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("compare_pfm", ROOT / "scripts" / "compare_pfm.py")
compare_pfm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compare_pfm)

# Each case: name, fog_render arguments. Odd sizes test partial CUDA blocks.
QUICK_CASES = [
    ("layered-angled-odd", ["--scene", "layered", "--camera", "angled", "--width", "97", "--height", "53",
                            "--volume-size", "32", "--step-size", "0.05"]),
    ("fog-front-odd", ["--scene", "fog", "--camera", "front", "--width", "61", "--height", "89",
                       "--volume-size", "24", "--step-size", "0.06"]),
    ("uniform-angled", ["--scene", "uniform", "--camera", "angled", "--width", "64", "--height", "64",
                        "--volume-size", "16", "--step-size", "0.08"]),
    ("empty-ground", ["--scene", "empty", "--width", "50", "--height", "33",
                      "--volume-size", "8", "--step-size", "0.1"]),
    ("layered-dark-clean", ["--scene", "layered", "--camera", "angled", "--no-ground", "--background", "0.02",
                            "--width", "130", "--height", "130", "--volume-size", "48", "--step-size", "0.04"]),
]
# Full-size workload from the proposal. Slow on one CPU thread, so only with --full.
FULL_CASES = [
    ("full-720", ["--scene", "layered", "--camera", "angled", "--no-ground", "--background", "0.02",
                  "--width", "720", "--height", "720", "--volume-size", "256", "--step-size", "0.0125"]),
]
CUDA_BLOCKS = [(16, 16), (8, 8), (32, 4), (16, 8), (32, 32)]


class Runner:
    def __init__(self, exe, work):
        self.exe, self.work = exe, work
        self.passed = self.failed = self.skipped = 0
        self.rows = []

    def render(self, case_args, backend_args, tag):
        pfm = self.work / f"{tag}.pfm"
        metrics = self.work / f"{tag}.json"
        command = [str(self.exe), *case_args, *backend_args, "--output", str(self.work / f"{tag}.ppm"),
                   "--linear-output", str(pfm), "--metrics", str(metrics)]
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode != 0:
            raise RuntimeError(f"{' '.join(command)}\n{result.stderr.strip()}")
        return pfm, json.loads(metrics.read_text())

    def check(self, label, reference, candidate, max_rmse, max_abs, report_only=False):
        rmse, worst, where = compare_pfm.compare(reference, candidate)
        ok = report_only or (rmse <= max_rmse and worst <= max_abs)
        status = "INFO" if report_only else ("PASS" if ok else "FAIL")
        print(f"  [{status}] {label}: RMSE {rmse:.3g}, max abs {worst:.3g} at {where}"
              + ("" if report_only else f" (limits {max_rmse:g} / {max_abs:g})"))
        if not report_only:
            if ok:
                self.passed += 1
            else:
                self.failed += 1
        return ok

    def fail(self, label, message):
        print(f"  [FAIL] {label}: {message}")
        self.failed += 1

    def passes(self, label):
        print(f"  [PASS] {label}")
        self.passed += 1

    def skip(self, label, why):
        print(f"  [SKIP] {label}: {why}")
        self.skipped += 1


def available_backends(exe):
    result = subprocess.run([str(exe), "--list-backends"], capture_output=True, text=True, check=True)
    found = {}
    for line in result.stdout.splitlines():
        name, _, rest = line.partition(":")
        found[name.strip()] = "[available]" in rest
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=pathlib.Path, default=ROOT / "build" / "fog_render")
    parser.add_argument("--require", default="", help="comma list of backends that must be available, e.g. openmp,cuda")
    parser.add_argument("--threads", default="1,2,4", help="OpenMP thread counts to compare")
    parser.add_argument("--full", action="store_true", help="also run the 720 x 720, 256^3 case")
    parser.add_argument("--openmp-rmse", type=float, default=0.0)
    parser.add_argument("--openmp-abs", type=float, default=0.0)
    # Starting values. Tune them after the first CUDA pilot on Euler, then keep them fixed.
    parser.add_argument("--cuda-rmse", type=float, default=1e-4)
    parser.add_argument("--cuda-abs", type=float, default=1e-3)
    args = parser.parse_args()

    if not args.exe.exists():
        parser.error(f"{args.exe} not found. Build first, for example with make.")
    backends = available_backends(args.exe)
    required = [name for name in args.require.split(",") if name]
    thread_list = [int(value) for value in args.threads.split(",") if value]

    cases = QUICK_CASES + (FULL_CASES if args.full else [])
    with tempfile.TemporaryDirectory(prefix="fog-validate-") as directory:
        runner = Runner(args.exe, pathlib.Path(directory))
        for name in required:
            if not backends.get(name, False):
                runner.fail(f"backend {name}", "required but not available in this build")
        for case_name, case_args in cases:
            print(f"\n{case_name}")
            try:
                reference, metrics = runner.render(case_args, ["--backend", "cpu"], f"{case_name}-cpu")
                again, _ = runner.render(case_args, ["--backend", "cpu"], f"{case_name}-cpu2")
                runner.check("serial is deterministic (two runs)", reference, again, 0, 0)
                if metrics["cpu_threads"] != 1:
                    runner.fail("serial thread count", f"expected 1, got {metrics['cpu_threads']}")

                if backends.get("openmp", False):
                    for count in thread_list:
                        pfm, info = runner.render(case_args, ["--backend", "openmp", "--threads", str(count)],
                                                  f"{case_name}-omp{count}")
                        runner.check(f"openmp {count} threads vs serial", reference, pfm,
                                     args.openmp_rmse, args.openmp_abs)
                        if info["cpu_threads"] != count:
                            runner.fail(f"openmp {count} threads", f"metrics report {info['cpu_threads']} threads")
                else:
                    runner.skip("openmp", "not available in this build")

                if backends.get("cuda", False):
                    first = None
                    for block_x, block_y in CUDA_BLOCKS:
                        pfm, _ = runner.render(case_args, ["--backend", "cuda", "--block-x", str(block_x),
                                                           "--block-y", str(block_y), "--density-access", "global"],
                                               f"{case_name}-cuda{block_x}x{block_y}")
                        runner.check(f"cuda global {block_x}x{block_y} vs serial", reference, pfm,
                                     args.cuda_rmse, args.cuda_abs)
                        if first is None:
                            first = pfm
                        else:
                            runner.check(f"cuda block {block_x}x{block_y} same as {CUDA_BLOCKS[0][0]}x{CUDA_BLOCKS[0][1]}",
                                         first, pfm, 0, 0)
                    # Texture access can differ slightly. Reported, not pass or fail.
                    try:
                        pfm, _ = runner.render(case_args, ["--backend", "cuda", "--density-access", "texture"],
                                               f"{case_name}-cudatex")
                        runner.check("cuda texture vs serial (report only)", reference, pfm, 0, 0, report_only=True)
                    except RuntimeError as error:
                        runner.skip("cuda texture", str(error).splitlines()[-1])
                    # 8-bit density storage loses precision on purpose. Its error is
                    # reported on its own line, not pass or fail.
                    for access in ["global", "texture"]:
                        try:
                            pfm, _ = runner.render(case_args, ["--backend", "cuda", "--density-access", access,
                                                               "--density-format", "u8"],
                                                   f"{case_name}-cudau8{access}")
                            runner.check(f"cuda u8 {access} vs serial float (report only)", reference, pfm, 0, 0,
                                         report_only=True)
                        except RuntimeError as error:
                            runner.skip(f"cuda u8 {access}", str(error).splitlines()[-1])
                else:
                    runner.skip("cuda", "not available in this build")
            except (RuntimeError, ValueError) as error:
                runner.fail(case_name, str(error))

        print(f"\nSummary: {runner.passed} passed, {runner.failed} failed, {runner.skipped} skipped")
        if runner.failed:
            print("VALIDATION FAILED")
            return 1
        print("VALIDATION OK" + (" (some backends were skipped)" if runner.skipped else ""))
        return 0


if __name__ == "__main__":
    sys.exit(main())
