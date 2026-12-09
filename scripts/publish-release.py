#!/usr/bin/env python3
"""Safely finish a GitHub release from six already validated native ZIPs."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[1]


def gh(*arguments: str, check: bool = True) -> subprocess.CompletedProcess:
    return subprocess.run(
        ["gh", *arguments], cwd=ROOT, text=True, capture_output=True, check=check
    )


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def release_info(repository: str, tag: str) -> dict | None:
    result = gh("api", f"repos/{repository}/releases/tags/{tag}", check=False)
    if result.returncode:
        if "HTTP 404" in result.stderr:
            return None
        raise RuntimeError(
            f"cannot inspect the existing release: {result.stderr.strip()}"
        )
    return json.loads(result.stdout)


def verify_existing(
    repository: str, tag: str, release: dict, files: list[Path]
) -> list[Path]:
    existing = {asset["name"]: asset for asset in release["assets"]}
    missing = []
    for path in files:
        asset = existing.get(path.name)
        if not asset:
            missing.append(path)
            continue
        remote_digest = asset.get("digest") or ""
        if remote_digest.startswith("sha256:"):
            actual = remote_digest.removeprefix("sha256:")
        else:
            with tempfile.TemporaryDirectory(prefix="cxx-release-verify-") as directory:
                gh(
                    "release",
                    "download",
                    tag,
                    "--repo",
                    repository,
                    "--pattern",
                    path.name,
                    "--dir",
                    directory,
                )
                actual = digest(Path(directory) / path.name)
        if actual != digest(path):
            raise ValueError(
                f"existing release asset differs; refusing to overwrite: {path.name}"
            )
    return missing


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--directory", type=Path, required=True)
    args = parser.parse_args()
    repository = os.environ.get("GITHUB_REPOSITORY")
    if not repository or not re.fullmatch(
        r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repository
    ):
        raise ValueError("GITHUB_REPOSITORY must identify the destination repository")
    if os.environ.get("GITHUB_REF_TYPE") != "tag":
        raise ValueError("publication requires a workflow run on a release tag")
    version = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
    if (
        not re.fullmatch(r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)", version)
        or args.tag != f"v{version}"
    ):
        raise ValueError("release tag and stable VERSION must agree")
    if os.environ.get("GITHUB_REF_NAME") != args.tag:
        raise ValueError("the requested release tag is not the workflow's tag")
    tag_commit = subprocess.check_output(
        ["git", "rev-parse", f"{args.tag}^{{commit}}"], cwd=ROOT, text=True
    ).strip()
    current_commit = subprocess.check_output(
        ["git", "rev-parse", "HEAD"], cwd=ROOT, text=True
    ).strip()
    if tag_commit != current_commit:
        raise ValueError("checkout does not match the release tag")
    identity = tomllib.loads(
        (ROOT / ".raplace/project.toml").read_text(encoding="utf-8")
    )["value"]
    prefix = identity["repository_name"]
    expected = {
        f"{prefix}-v{version}-{operating_system}-{architecture}.zip"
        for operating_system in ("linux", "macos", "windows")
        for architecture in ("x86_64", "arm64")
    }
    directory = args.directory.resolve()
    archives = sorted(directory.glob("*.zip"))
    if {path.name for path in archives} != expected:
        raise ValueError(
            "the release must contain exactly one correctly named ZIP for each of the six supported platforms"
        )
    checksums = directory / "SHA256SUMS"
    contents = "".join(f"{digest(path)}  {path.name}\n" for path in archives)
    if checksums.exists() and checksums.read_text(encoding="utf-8") != contents:
        raise ValueError("existing local SHA256SUMS differs")
    if not checksums.exists():
        checksums.write_text(contents, encoding="utf-8", newline="\n")
    files = [*archives, checksums]

    release = release_info(repository, args.tag)
    if release is not None:
        missing = verify_existing(repository, args.tag, release, files)
    else:
        # Create a draft first, so partial uploads remain recoverable.
        result = gh(
            "release",
            "create",
            args.tag,
            "--repo",
            repository,
            "--verify-tag",
            "--draft",
            "--generate-notes",
            check=False,
        )
        if result.returncode:
            release = release_info(repository, args.tag)
            if release is None:
                raise RuntimeError(f"cannot create release: {result.stderr.strip()}")
            missing = verify_existing(repository, args.tag, release, files)
        else:
            release = release_info(repository, args.tag)
            if release is None:
                raise RuntimeError("created release could not be read back")
            missing = verify_existing(repository, args.tag, release, files)
    if missing:
        # gh upload refuses an existing name unless --clobber is supplied.
        gh(
            "release",
            "upload",
            args.tag,
            *(str(path) for path in missing),
            "--repo",
            repository,
        )
    release = release_info(repository, args.tag)
    if release is None or verify_existing(repository, args.tag, release, files):
        raise RuntimeError("release assets were not all present after upload")
    if release["draft"]:
        gh("release", "edit", args.tag, "--repo", repository, "--draft=false")
    print(f"Verified release assets for {repository} {args.tag}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as exc:
        print(f"release publication: {exc}", file=sys.stderr)
        sys.exit(1)
