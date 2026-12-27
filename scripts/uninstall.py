#!/usr/bin/env python3
"""Remove files recorded by CMake's install manifest within the chosen prefix."""

import argparse
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build-dir", required=True)
parser.add_argument("--prefix", required=True)
parser.add_argument("--destdir", default="")
args = parser.parse_args()
raw_prefix = Path(args.prefix)
if args.destdir:
    destdir = Path(args.destdir).resolve()
    if not raw_prefix.is_absolute():
        raise SystemExit(f"PREFIX must be absolute when DESTDIR is set: {args.prefix}")
    prefix = (destdir / raw_prefix.relative_to(raw_prefix.anchor)).resolve()
else:
    destdir = None
    prefix = raw_prefix.resolve()
manifest = Path(args.build_dir) / "install_manifest.txt"
if not manifest.is_file():
    raise SystemExit(f"No install manifest at {manifest}; install this build first")
paths = [
    Path(line) for line in manifest.read_text(encoding="utf-8").splitlines() if line
]
targets = []
for path in paths:
    if not path.is_absolute():
        raise SystemExit(f"Refusing to remove a non-absolute path: {path}")
    target = destdir / path.relative_to(path.anchor) if destdir else path
    if not target.resolve().is_relative_to(prefix):
        raise SystemExit(f"Refusing to remove a path outside {prefix}: {target}")
    if target.exists() and target.is_dir() and not target.is_symlink():
        raise SystemExit(f"Refusing to remove a directory: {target}")
    targets.append(target)
for target in targets:
    if target.exists() or target.is_symlink():
        print(f"Removing {target}")
        target.unlink()
