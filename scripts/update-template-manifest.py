#!/usr/bin/env python3
"""Record the clean template files that initialization is allowed to rewrite."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
MANIFEST = ROOT / ".template-manifest.json"


def fingerprint(path: Path) -> str:
    data = path.read_bytes()
    if b"\0" not in data:
        try:
            data.decode("utf-8")
            data = data.replace(b"\r\n", b"\n")
        except UnicodeDecodeError:
            pass
    return hashlib.sha256(data).hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    entries = subprocess.run(
        ["git", "-C", str(ROOT), "ls-files", "--stage", "-z"],
        check=True,
        capture_output=True,
    ).stdout
    files = {}
    for entry in entries.split(b"\0"):
        if not entry:
            continue
        metadata, name = entry.split(b"\t", 1)
        mode, _, stage = metadata.decode("ascii").split()
        path = os.fsdecode(name).replace("\\", "/")
        if stage != "0" or mode == "120000":
            raise ValueError(f"unsupported index entry: {path}")
        if mode == "160000" or path == MANIFEST.name:
            continue
        files[path] = fingerprint(ROOT / path)
    contents = (
        json.dumps({"format": 1, "files": dict(sorted(files.items()))}, indent=2) + "\n"
    )
    if args.check:
        if (
            not MANIFEST.is_file()
            or MANIFEST.read_text(encoding="utf-8").replace("\r\n", "\n") != contents
        ):
            raise ValueError(
                "template manifest is stale; run python scripts/update-template-manifest.py"
            )
    else:
        MANIFEST.write_text(contents, encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        print(f"template manifest: {exc}", file=sys.stderr)
        sys.exit(1)
