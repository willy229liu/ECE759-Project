#!/usr/bin/env python3
"""The shared Fog Lab entry point for macOS, Windows, and Linux."""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
WINDOWS = sys.platform == "win32"
SUFFIX = ".exe" if WINDOWS else ""
VENV = ROOT / ".venv-build"
TOOLS = VENV / ("Scripts" if WINDOWS else "bin")


def run_build_command(command, env=None):
    """Keep routine build output out of the app launch; show diagnostics on failure."""
    result = subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace")
    if result.returncode:
        print(result.stdout, file=sys.stderr)
        print("Fog Lab could not build. A C++17 compiler and platform SDK are required.\n"
              "Windows: install Visual Studio Build Tools with 'Desktop development with C++'.\n"
              "Windows CUDA builds also need the NVIDIA CUDA Toolkit.\n"
              "Then rerun this same script.", file=sys.stderr)
        raise SystemExit(result.returncode)


def find_cuda_windows():
    """Return the CUDA Toolkit folder, or None. Prefer CUDA_PATH, else the newest install."""
    folders = []
    if os.environ.get("CUDA_PATH"):
        folders.append(pathlib.Path(os.environ["CUDA_PATH"]))
    install_root = pathlib.Path(r"C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA")
    if install_root.is_dir():
        versions = sorted(install_root.glob("v*"), key=lambda path: version_key(path.name))
        versions.reverse()
        for folder in versions:
            folders.append(folder)
    for folder in folders:
        if (folder / "bin" / "nvcc.exe").is_file():
            return folder
    return None


def version_key(name):
    """Turn a folder name such as 'v13.5' into (13, 5) so versions sort correctly."""
    numbers = []
    for part in name.lstrip("v").split("."):
        if part.isdigit():
            numbers.append(int(part))
        else:
            numbers.append(0)
    return tuple(numbers)


def msvc_environment():
    """Return the environment that Visual Studio's vcvars64.bat sets up (the x64 MSVC compiler)."""
    vswhere = (pathlib.Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
               / "Microsoft Visual Studio" / "Installer" / "vswhere.exe")
    if not vswhere.is_file():
        return None
    result = subprocess.run([str(vswhere), "-latest", "-products", "*",
                             "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                             "-property", "installationPath"],
                            stdout=subprocess.PIPE, text=True, errors="replace")
    install = result.stdout.strip()
    if not install:
        return None
    vcvars = pathlib.Path(install) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    if not vcvars.is_file():
        return None
    # Run vcvars64.bat in cmd.exe, then print every variable it set with "set".
    result = subprocess.run(f'call "{vcvars}" >nul 2>&1 && set', shell=True,
                            stdout=subprocess.PIPE, text=True, errors="replace")
    if result.returncode:
        return None
    env = {}
    for line in result.stdout.splitlines():
        if "=" in line:
            name, value = line.split("=", 1)
            env[name] = value
    return env


def windows_cuda_environment():
    """nvcc on Windows works only with MSVC, so build the CUDA viewer with MSVC and Ninja."""
    cuda = find_cuda_windows()
    if cuda is None:
        raise SystemExit("Fog Lab: --build-cuda needs the NVIDIA CUDA Toolkit, but nvcc.exe "
                         "was not found.\nInstall it, for example with: "
                         "winget install --id Nvidia.CUDA --exact")
    env = msvc_environment()
    if env is None:
        raise SystemExit("Fog Lab: --build-cuda on Windows needs Visual Studio 2022 (or Build "
                         "Tools) with 'Desktop development with C++'.")
    env["CUDA_PATH"] = str(cuda)
    # bin has nvcc.exe; bin\x64 has the CUDA runtime DLL that the viewer loads.
    env["PATH"] = str(cuda / "bin") + ";" + str(cuda / "bin" / "x64") + ";" + env["PATH"]
    # Use MSVC, not another compiler on PATH (for example MinGW g++).
    env["CC"] = "cl"
    env["CXX"] = "cl"
    env["CUDAHOSTCXX"] = "cl"
    return env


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
    env = None
    if WINDOWS and flags.build_cuda:
        env = windows_cuda_environment()
    new_build = not (build / "CMakeCache.txt").exists()
    if new_build and not WINDOWS:
        ninja = shutil.which("ninja") or str(TOOLS / "ninja")
        if pathlib.Path(ninja).is_file():
            configure += ["-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=" + ninja]
    if new_build and env is not None:
        # Visual Studio ships its own ninja.exe, and vcvars64.bat puts it on PATH.
        ninja = shutil.which("ninja", path=env["PATH"]) or str(TOOLS / "ninja.exe")
        if not pathlib.Path(ninja).is_file():
            raise SystemExit("Fog Lab: the Windows CUDA build needs Ninja, but it was not found.")
        configure += ["-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=" + ninja]
    print("[Fog Lab] Preparing viewer...", flush=True)
    run_build_command(configure, env)
    run_build_command([cmake, "--build", str(build), "--config", "Release",
                       "--target", "fog_viewer", "--parallel", "2"], env)
    candidates = [build / ("fog_viewer" + SUFFIX), build / "Release" / ("fog_viewer" + SUFFIX)]
    executable = next((path for path in candidates if path.is_file()), None)
    if executable is None:
        raise SystemExit(f"Fog Lab was built, but the viewer could not be located in {build}.")
    print("[Fog Lab] Starting viewer...", flush=True)
    return subprocess.call([str(executable), *viewer_args], cwd=ROOT, env=env)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        raise SystemExit(130)
    except (OSError, subprocess.CalledProcessError) as error:
        raise SystemExit("Fog Lab startup failed: " + str(error))
