#!/usr/bin/env python3
"""Run binding tests against the native build tree and isolated caches."""

import argparse
import hashlib
import os
import platform
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("language", choices=("rust", "go", "python"))
parser.add_argument("--library-dir", required=True)
parser.add_argument("--generated-dir", required=True)
parser.add_argument("--library-name", required=True)
parser.add_argument("--native-library", required=True)
parser.add_argument("--pkg-config-dir", required=True)
parser.add_argument("--source-cache", required=True)
parser.add_argument("--build-cache", required=True)
parser.add_argument("--linkage", choices=("static", "shared"), required=True)
parser.add_argument("--experimental-http", action="store_true")
parser.add_argument("--ffmpeg", action="store_true")
args = parser.parse_args()

env = os.environ.copy()
env["GETMEDIA_LIB_DIR"] = args.library_dir
env["GETMEDIA_LINK"] = args.linkage
env["PKG_CONFIG_PATH"] = (
    args.pkg_config_dir + os.pathsep + env.get("PKG_CONFIG_PATH", "")
)
for name in ("PATH", "LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH"):
    env[name] = args.library_dir + os.pathsep + env.get(name, "")
env["CARGO_TARGET_DIR"] = str(Path(args.build_cache) / "rust-bindings")
env["GOCACHE"] = str(Path(args.build_cache) / "go")
env["GOMODCACHE"] = str(Path(args.source_cache) / "go-modules")
if args.language == "python":
    env["GETMEDIA_LIBRARY"] = args.native_library
    if os.name == "nt" and "GETMEDIA_DLL_DIRS" not in env:
        directories = []
        for entry in env["PKG_CONFIG_PATH"].split(os.pathsep):
            if entry:
                candidate = Path(entry).parent.parent / "bin"
                if candidate.is_dir():
                    directories.append(str(candidate))
        env["GETMEDIA_DLL_DIRS"] = os.pathsep.join(directories)
    env["UV_CACHE_DIR"] = str(Path(args.source_cache) / "uv")
    env["UV_PROJECT_ENVIRONMENT"] = str(Path(args.build_cache) / "python-bindings")
    command = ["uv", "run", "--locked", "pytest"]
elif args.language == "rust":
    command = ["cargo", "test", "--locked", "--workspace"]
    if args.ffmpeg:
        command.extend(["--features", "ffmpeg"])
    elif args.experimental_http:
        command.extend(["--features", "experimental-http"])
else:
    if os.name == "nt" and platform.machine().lower() in {"arm64", "aarch64"}:
        # The hosted runner also has x64 MinGW; select the native ARM compiler.
        env.setdefault("CC", "clang")
    # Go does not track external headers and libraries in its build cache.
    # A content fingerprint in the cgo flags invalidates only affected builds.
    digest = hashlib.sha256()
    inputs = [
        root / "include/libgetmedia/lib.h",
        Path(args.generated_dir) / "libgetmedia/export.h",
    ]
    if args.experimental_http:
        inputs.append(root / "include/getmedia/stream.h")
        inputs.append(root / "include/getmedia/download.h")
    if args.ffmpeg:
        inputs.append(root / "include/getmedia/remux.h")
    inputs.extend(
        path
        for path in sorted(Path(args.library_dir).iterdir())
        if path.is_file()
        and args.library_name in path.name
        and path.suffix.lower() in {".a", ".lib", ".dll", ".so", ".dylib"}
    )
    for path in inputs:
        digest.update(path.read_bytes())
    env["CGO_CFLAGS"] = (
        env.get("CGO_CFLAGS", "")
        + " -DGETMEDIA_BINDING_HASH=0x"
        + digest.hexdigest()[:16]
    )
    command = ["go", "test", "-count=1"]
    if args.ffmpeg:
        command.extend(["-tags", "getmedia_experimental,getmedia_ffmpeg"])
    elif args.experimental_http:
        command.extend(["-tags", "getmedia_experimental"])
    command.append("./...")
subprocess.run(command, cwd=root / "ffi" / args.language, env=env, check=True)
