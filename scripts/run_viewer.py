#!/usr/bin/env python3
"""The shared Fog Lab entry point for macOS, Windows, and Linux."""
import argparse
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
WINDOWS = sys.platform == "win32"
SUFFIX = ".exe" if WINDOWS else ""
VENV = ROOT / ".venv-build"
TOOLS = VENV / ("Scripts" if WINDOWS else "bin")


def run_build_command(command):
    """Keep routine build output out of the app launch; show diagnostics on failure."""
    result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace")
    if result.returncode:
        print(result.stdout, file=sys.stderr)
        print("Fog Lab could not build. A C++17 compiler and platform SDK are required.\n"
              "Windows: install Visual Studio Build Tools with 'Desktop development with C++'.\n"
              "Then rerun this same script.", file=sys.stderr)
        raise SystemExit(result.returncode)


def build_tools():
    cmake = shutil.which("cmake") or str(TOOLS / ("cmake" + SUFFIX))
    if not pathlib.Path(cmake).is_file():
        print("[Fog Lab] Installing local build tools (first run only)...", flush=True)
        subprocess.run([sys.executable, "-m", "venv", str(VENV)], check=True)
        python = TOOLS / ("python.exe" if WINDOWS else "python")
        subprocess.run([str(python), "-m", "pip", "install", "--disable-pip-version-check",
                        "-r", str(ROOT / "requirements-build.txt")], check=True)
        cmake = str(TOOLS / ("cmake" + SUFFIX))
    return cmake


def main():
    parser = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
    parser.add_argument("--build-openmp", action="store_true")
    parser.add_argument("--build-cuda", action="store_true")
    flags, viewer_args = parser.parse_known_args()
    cmake = build_tools()
    build = ROOT / ("build-app" + ("-openmp" if flags.build_openmp else "")
                    + ("-cuda" if flags.build_cuda else ""))
    configure = [cmake, "-S", str(ROOT), "-B", str(build),
                 "-DCMAKE_BUILD_TYPE=Release", "-DFOG_BUILD_VIEWER=ON",
                 "-DFOG_ENABLE_OPENMP=" + ("ON" if flags.build_openmp else "OFF"),
                 "-DFOG_ENABLE_CUDA=" + ("ON" if flags.build_cuda else "OFF")]
    if flags.build_cuda:
        configure += ["-DCMAKE_CUDA_ARCHITECTURES=native"]
    if not (build / "CMakeCache.txt").exists() and not WINDOWS:
        ninja = shutil.which("ninja") or str(TOOLS / "ninja")
        if pathlib.Path(ninja).is_file():
            configure += ["-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=" + ninja]
    print("[Fog Lab] Preparing viewer...", flush=True)
    run_build_command(configure)
    run_build_command([cmake, "--build", str(build), "--config", "Release",
                       "--target", "fog_viewer", "--parallel", "2"])
    candidates = [build / ("fog_viewer" + SUFFIX), build / "Release" / ("fog_viewer" + SUFFIX)]
    executable = next((path for path in candidates if path.is_file()), None)
    if executable is None:
        raise SystemExit(f"Fog Lab was built, but the viewer could not be located in {build}.")
    print("[Fog Lab] Starting viewer...", flush=True)
    return subprocess.call([str(executable), *viewer_args], cwd=ROOT)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        raise SystemExit(130)
    except (OSError, subprocess.CalledProcessError) as error:
        raise SystemExit("Fog Lab startup failed: " + str(error))
