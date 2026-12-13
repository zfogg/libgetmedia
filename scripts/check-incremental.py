#!/usr/bin/env python3
"""Verify Ninja rebuild boundaries in an isolated clone of the committed tree."""

import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent


def run(*args, cwd, capture=False, env=None):
    result = subprocess.run(
        args,
        cwd=cwd,
        env=env,
        text=True,
        stdout=subprocess.PIPE if capture else None,
        stderr=subprocess.STDOUT if capture else None,
        check=True,
    )
    return result.stdout or ""


def main():
    with tempfile.TemporaryDirectory(prefix="libgetmedia-incremental-") as temp:
        root = Path(temp) / "project"
        run("git", "clone", "--quiet", "--no-hardlinks", str(ROOT), str(root), cwd=ROOT)
        run("git", "submodule", "update", "--init", "--recursive", cwd=root)
        env = os.environ.copy()
        raplace = env.get("RAPLACE_EXECUTABLE")
        if not raplace:
            raise RuntimeError(
                "set RAPLACE_EXECUTABLE to a previously built host binary"
            )
        cache = ROOT / ".cmake-cache"
        run(
            "cmake",
            "-S",
            ".",
            "-B",
            "build/check",
            "-G",
            "Ninja",
            "-DCMAKE_BUILD_TYPE=Debug",
            f"-DDEPENDENCY_CACHE_ROOT={cache.as_posix()}",
            cwd=root,
            env=env,
        )
        # Keep the working tree dirty throughout the edit cases, so version metadata is stable.
        with (root / "README.md").open("a", encoding="utf-8") as out:
            out.write("\nIncremental verification.\n")
        run("cmake", "--build", "build/check", "--parallel", "2", cwd=root, env=env)
        build = lambda: run(
            "cmake",
            "--build",
            "build/check",
            "--parallel",
            "2",
            cwd=root,
            env=env,
            capture=True,
        )
        output = build()
        if "Building " in output or "Linking " in output:
            raise AssertionError("no-op build compiled or linked:\n" + output)
        cases = [
            ("src/media/hls/playlist.c", ("playlist.c",), ("src/cli/main.cpp",)),
            ("src/cli/main.cpp", ("src/cli/main.cpp",), ("playlist.c",)),
            ("include/libgetmedia/lib.h", ("src/version.c", "src/cli/main.cpp"), ()),
            (
                "tests/unit/test.c",
                ("tests/unit/test.c",),
                ("src/version.c", "src/cli/main.cpp"),
            ),
        ]
        for name, required, forbidden in cases:
            path = root / name
            if not path.exists():
                raise RuntimeError(f"test fixture missing: {name}")
            with path.open("a", encoding="utf-8") as out:
                out.write("\n")
            output = build()
            for needle in required:
                if needle not in output.replace("\\", "/"):
                    raise AssertionError(f"{name} did not rebuild {needle}:\n{output}")
            for needle in forbidden:
                if needle in output.replace("\\", "/"):
                    raise AssertionError(
                        f"{name} rebuilt unrelated {needle}:\n{output}"
                    )
            print(f"PASS {name}", flush=True)
        print("PASS unchanged build and edit boundaries", flush=True)


if __name__ == "__main__":
    main()
