#!/usr/bin/env python3
"""Remove files recorded by CMake's install manifest within the chosen prefix."""

from __future__ import annotations

import argparse
import os
from pathlib import Path


def uninstall(
    build_dir: str | Path,
    raw_prefix: str | Path,
    raw_destdir: str = "",
    *,
    is_windows: bool = os.name == "nt",
) -> list[Path]:
    prefix_path = Path(raw_prefix)
    if raw_destdir:
        if is_windows:
            raise SystemExit(
                "DESTDIR staging is not supported on Windows; uninstall directly from PREFIX"
            )
        destdir: Path | None = Path(raw_destdir).resolve()
        if not prefix_path.is_absolute():
            raise SystemExit(
                f"PREFIX must be absolute when DESTDIR is set: {raw_prefix}"
            )
        prefix = (destdir / prefix_path.relative_to(prefix_path.anchor)).resolve()
    else:
        destdir = None
        prefix = prefix_path.resolve()

    manifest = Path(build_dir) / "install_manifest.txt"
    if not manifest.is_file():
        raise SystemExit(f"No install manifest at {manifest}; install this build first")
    paths = [
        Path(line) for line in manifest.read_text(encoding="utf-8").splitlines() if line
    ]
    targets: list[Path] = []
    for path in paths:
        if not path.is_absolute():
            raise SystemExit(f"Refusing to remove a non-absolute path: {path}")
        target = destdir / path.relative_to(path.anchor) if destdir else path
        if not target.resolve().is_relative_to(prefix):
            raise SystemExit(f"Refusing to remove a path outside {prefix}: {target}")
        if target.exists() and target.is_dir() and not target.is_symlink():
            raise SystemExit(f"Refusing to remove a directory: {target}")
        targets.append(target)

    removed: list[Path] = []
    for target in targets:
        if target.exists() or target.is_symlink():
            print(f"Removing {target}")
            target.unlink()
            removed.append(target)
    return removed


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--prefix", required=True)
    parser.add_argument("--destdir", default="")
    args = parser.parse_args(argv)
    uninstall(args.build_dir, args.prefix, args.destdir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
