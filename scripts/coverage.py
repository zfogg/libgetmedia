#!/usr/bin/env python3
"""Run Clang-instrumented tests and write an LCOV report."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib

root = Path(__file__).resolve().parent.parent
build = root / "build/coverage"
for tool in ("cmake", "ctest", "llvm-profdata", "llvm-cov"):
    if not shutil.which(tool):
        raise SystemExit(f"coverage requires {tool} on PATH")

configure = ["cmake", "--preset", "coverage", "-DCXX_TEMPLATE_BUILD_TESTS=ON"]
if os.environ.get("RAPLACE_EXECUTABLE"):
    configure.append("-DRAPLACE_EXECUTABLE=" + os.environ["RAPLACE_EXECUTABLE"])
subprocess.run(configure, cwd=root, check=True)
subprocess.run(
    [
        "cmake",
        "--build",
        "--preset",
        "coverage",
        "--parallel",
        os.environ.get("CXX_TEMPLATE_JOBS", "2"),
    ],
    cwd=root,
    check=True,
)
build.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="coverage-raw-", dir=build) as directory:
    raw = Path(directory).resolve()
    if not raw.is_relative_to(build.resolve()):
        raise ValueError("coverage directory escaped the build directory")
    env = os.environ.copy()
    env["LLVM_PROFILE_FILE"] = str(raw / "%p-%m.profraw")
    subprocess.run(
        [
            "ctest",
            "--preset",
            "coverage",
            "--output-on-failure",
            "--parallel",
            os.environ.get("CXX_TEMPLATE_JOBS", "2"),
        ],
        cwd=root,
        env=env,
        check=True,
    )
    profiles = sorted(raw.glob("*.profraw"))
    if not profiles:
        raise RuntimeError("the test run produced no LLVM profiles")
    merged = build / "coverage.profdata"
    subprocess.run(
        [
            "llvm-profdata",
            "merge",
            "-sparse",
            *(str(p) for p in profiles),
            "-o",
            str(merged),
        ],
        check=True,
    )
    identity = tomllib.loads(
        (root / ".raplace/project.toml").read_text(encoding="utf-8")
    )["value"]
    suffix = ".exe" if os.name == "nt" else ""
    objects = [
        build / f"cxx-template-test{suffix}",
        build / f"cxx-template-catch{suffix}",
        build / f"{identity['cli_name']}{suffix}",
    ]
    objects = [path for path in objects if path.is_file()]
    if not objects:
        raise RuntimeError("no instrumented test executables were found")
    command = [
        "llvm-cov",
        "export",
        "--format=lcov",
        f"--instr-profile={merged}",
        str(objects[0]),
        "--ignore-filename-regex=([/\\\\]\\.cmake-cache[/\\\\]|[/\\\\]deps[/\\\\])",
    ]
    for obj in objects[1:]:
        command.extend(["--object", str(obj)])
    report = build / "coverage.lcov"
    with report.open("w", encoding="utf-8", newline="\n") as output:
        subprocess.run(command, cwd=root, stdout=output, check=True)
    if not report.stat().st_size:
        raise RuntimeError("LLVM produced an empty coverage report")
    print(f"Coverage report: {report}", flush=True)
