#!/usr/bin/env python3
"""Verify sccache hits for LLD's distributed ThinLTO backend jobs."""

import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
if not shutil.which("sccache"):
    raise SystemExit("sccache with --dtlto support is required")
with socket.socket() as listener:
    listener.bind(("127.0.0.1", 0))
    port = listener.getsockname()[1]
env = os.environ.copy()
env["SCCACHE_SERVER_PORT"] = str(port)


def run(*args, capture=False):
    result = subprocess.run(
        args, cwd=root, env=env, check=True, text=True, capture_output=capture
    )
    return result.stdout if capture else ""


def llvm_ir_hits():
    stats = json.loads(
        run("sccache", "--show-stats", "--stats-format", "json", capture=True)
    )
    return stats["stats"]["cache_hits"].get("counts", {}).get("LLVM IR", 0)


run("sccache", "--start-server")
try:
    build_root = root / "build"
    build_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(
        prefix="sccache-lto-check-", dir=build_root
    ) as directory:
        build = Path(directory).resolve()
        if not build.is_relative_to(build_root.resolve()):
            raise ValueError("cache test directory escaped the build directory")
        configure = run(
            "cmake",
            "-S",
            str(root),
            "-B",
            str(build),
            "-G",
            "Ninja",
            "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_LINKER_TYPE=LLD",
            "-DCMAKE_C_COMPILER=" + env.get("C_COMPILER", "clang"),
            "-DCMAKE_CXX_COMPILER=" + env.get("CXX_COMPILER", "clang++"),
            "-DGETMEDIA_BUILD_TESTS=OFF",
            "-DGETMEDIA_BUILD_STATIC=OFF",
            "-DGETMEDIA_BUILD_SHARED=ON",
            "-DGETMEDIA_EXPERIMENTAL_HTTP=ON",
            capture=True,
        )
        print(configure, end="")
        if "sccache ThinLTO backend caching enabled" not in configure:
            raise RuntimeError(
                "sccache ThinLTO backend caching was not enabled; use compatible Clang, LLD, llvm-ar and sccache"
            )
        run("cmake", "--build", str(build), "--parallel", env.get("GETMEDIA_JOBS", "2"))
        before = llvm_ir_hits()
        run(
            "cmake",
            "--build",
            str(build),
            "--clean-first",
            "--parallel",
            env.get("GETMEDIA_JOBS", "2"),
        )
        after = llvm_ir_hits()
        print(f"sccache LLVM IR backend hits: {before} -> {after}", flush=True)
        if after <= before:
            raise RuntimeError("clean relink produced no LLVM IR backend cache hits")
finally:
    subprocess.run(
        ["sccache", "--stop-server"],
        cwd=root,
        env=env,
        check=False,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
