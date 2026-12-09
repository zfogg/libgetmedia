#!/usr/bin/env python3
"""Remove files recorded by CMake's install manifest within the chosen prefix."""

import argparse
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build-dir", required=True)
parser.add_argument("--prefix", required=True)
args = parser.parse_args()
prefix = Path(args.prefix).resolve()
manifest = Path(args.build_dir) / "install_manifest.txt"
if not manifest.is_file():
    raise SystemExit(f"No install manifest at {manifest}; install this build first")
paths = [
    Path(line) for line in manifest.read_text(encoding="utf-8").splitlines() if line
]
for path in paths:
    if not path.is_absolute() or not path.resolve().is_relative_to(prefix):
        raise SystemExit(f"Refusing to remove a path outside {prefix}: {path}")
    if path.exists() and path.is_dir() and not path.is_symlink():
        raise SystemExit(f"Refusing to remove a directory: {path}")
for path in paths:
    if path.exists() or path.is_symlink():
        print(f"Removing {path}")
        path.unlink()
