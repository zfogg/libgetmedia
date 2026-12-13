#!/usr/bin/env python3
"""Verify compiler-cache hits using two isolated, clean CMake build trees."""

import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parent.parent
if not shutil.which("sccache"):
    raise SystemExit("sccache is required for this check")
with socket.socket() as listener:
    listener.bind(("127.0.0.1", 0))
    port = listener.getsockname()[1]
env = os.environ.copy()
env["SCCACHE_SERVER_PORT"] = str(port)
if env.get("SCCACHE_DIR"):
    pass  # Honor an explicit cache directory.
elif os.name == "nt":
    env["SCCACHE_DIR"] = (
        str(Path(env["LOCALAPPDATA"]) / "Temp" / "sccache")
        if env.get("LOCALAPPDATA")
        else str(Path(env.get("TEMP", ".")) / "sccache")
    )
else:
    env["SCCACHE_DIR"] = str(
        Path(env.get("XDG_CACHE_HOME", str(Path.home() / ".cache"))) / "sccache"
    )


def run(*command: str, capture: bool = False) -> str:
    result = subprocess.run(
        command, cwd=root, env=env, check=True, text=True, capture_output=capture
    )
    return result.stdout if capture else ""


def hits() -> int:
    stats = json.loads(
        run("sccache", "--show-stats", "--stats-format", "json", capture=True)
    )
    return sum(stats["stats"]["cache_hits"].get("counts", {}).values())


run("sccache", "--start-server")
try:
    build_root = root / "build"
    build_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(
        prefix="sccache-check-", dir=build_root
    ) as directory:
        temporary = Path(directory).resolve()
        if not temporary.is_relative_to(build_root.resolve()):
            raise ValueError("cache test directory escaped the build directory")
        for name in ("first", "second"):
            build = temporary / name
            args = [
                "cmake",
                "-S",
                str(root),
                "-B",
                str(build),
                "-G",
                "Ninja",
                "-DCMAKE_BUILD_TYPE=Debug",
                "-DCMAKE_C_COMPILER=" + env.get("C_COMPILER", "clang"),
                "-DCMAKE_CXX_COMPILER=" + env.get("CXX_COMPILER", "clang++"),
                "-DGETMEDIA_BUILD_TESTS=OFF",
                "-DGETMEDIA_BUILD_SHARED=OFF",
            ]
            if env.get("GETMEDIA_CACHE_CHECK_EXPERIMENTAL") == "1":
                args.append("-DGETMEDIA_EXPERIMENTAL_HTTP=ON")
            if env.get("RAPLACE_EXECUTABLE"):
                args.append("-DRAPLACE_EXECUTABLE=" + env["RAPLACE_EXECUTABLE"])
            run(*args)
            run(
                "cmake",
                "--build",
                str(build),
                "--parallel",
                env.get("GETMEDIA_JOBS", "2"),
            )
            before = hits()
            run(
                "cmake",
                "--build",
                str(build),
                "--clean-first",
                "--parallel",
                env.get("GETMEDIA_JOBS", "2"),
            )
            after = hits()
            print(f"sccache hits in {name} fresh tree: {before} -> {after}", flush=True)
            if after <= before:
                raise RuntimeError(
                    f"the clean rebuild in {name} produced no compiler-cache hits"
                )
finally:
    subprocess.run(
        ["sccache", "--stop-server"],
        cwd=root,
        env=env,
        stdout=subprocess.DEVNULL,
        check=False,
    )
