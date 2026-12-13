#!/usr/bin/env python3
"""Install pinned CI tools into a fresh temporary virtual environment."""

import os
from pathlib import Path
import platform
import re
import subprocess
import sys
import tempfile
import venv

root = Path(__file__).resolve().parent.parent
system = platform.system()
cache_root = root / ".cmake-cache"
distro = os.environ.get("GETMEDIA_DOCKER_DISTRO")
if distro or Path("/.dockerenv").is_file():
    if not distro:
        release = Path("/etc/os-release")
        match = re.search(
            r"^ID=[\"']?([A-Za-z0-9_-]+)",
            release.read_text(encoding="utf-8"),
            re.MULTILINE,
        )
        distro = match.group(1) if match else "unknown"
    cache_root /= "docker"
elif os.environ.get("WSL_DISTRO_NAME"):
    distro = os.environ["WSL_DISTRO_NAME"]
    cache_root /= "wsl"
if distro:
    distro = distro.lower()
    if not re.fullmatch(r"[a-z0-9_.-]+", distro):
        raise SystemExit("invalid container or WSL distribution identifier")
    distro = next(
        (
            name
            for prefix, name in (
                ("ubuntu", "Ubuntu"),
                ("arch", "Arch"),
                ("fedora", "Fedora"),
                ("debian", "Debian"),
            )
            if distro == prefix
            or distro.startswith(prefix + "-")
            or distro.startswith(prefix + ".")
        ),
        distro,
    )
    cache_root /= distro
arch = platform.machine().lower()
if arch in {"x86_64", "amd64", "x64"}:
    arch = "amd64"
elif arch in {"aarch64", "arm64"}:
    arch = "arm64"
else:
    raise SystemExit(f"unsupported bootstrap architecture: {arch}")
target = (
    {"Windows": "Windows", "Darwin": "macOS", "Linux": "Linux"}[system] + "-" + arch
)
build_type = os.environ.get("GETMEDIA_SETUP_BUILD_TYPE", "Release")
if build_type not in {"Debug", "Release", "RelWithDebInfo", "MinSizeRel"}:
    raise SystemExit(f"unsupported build type: {build_type}")
base = cache_root / build_type
# Virtual environments contain absolute interpreter paths in their launchers.
# They must not be restored from the relocatable dependency cache. GitHub's
# RUNNER_TEMP is job-scoped; outside Actions, use the platform temp directory.
environment = Path(
    tempfile.mkdtemp(
        prefix="getmedia-ci-tools-", dir=os.environ.get("RUNNER_TEMP") or None
    )
)
bin_dir = environment / ("Scripts" if os.name == "nt" else "bin")
python = bin_dir / ("python.exe" if os.name == "nt" else "python")
venv.EnvBuilder(with_pip=True).create(environment)
env = os.environ.copy()
env["PIP_CACHE_DIR"] = str(base / "src" / target / "pip")
env["PIP_DISABLE_PIP_VERSION_CHECK"] = "1"
subprocess.run(
    [
        str(python),
        "-m",
        "pip",
        "install",
        "--only-binary=:all:",
        "--require-hashes",
        "-r",
        str(root / "scripts/ci-tools-requirements.txt"),
    ],
    env=env,
    check=True,
    stdout=sys.stderr,
)
if os.environ.get("GITHUB_PATH"):
    with open(os.environ["GITHUB_PATH"], "a", encoding="utf-8") as github_path:
        github_path.write(str(bin_dir) + "\n")
print(bin_dir)
