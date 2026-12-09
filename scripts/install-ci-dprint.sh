#!/usr/bin/env bash
set -euo pipefail

# GitHub's trusted formatter job runs on Linux x86-64. Pin the release asset
# and verify its digest before executing it; downloaded tools stay in cache.
root=$(git rev-parse --show-toplevel)
directory="$root/.cmake-cache/Debug/build/Linux-amd64/dprint-0.66.1"
archive="$directory/dprint.zip"
mkdir -p "$directory"
if [[ ! -f "$archive" ]]; then
	curl --fail --location --retry 3 --output "$archive" \
		https://github.com/dprint/dprint/releases/download/0.66.1/dprint-x86_64-unknown-linux-gnu.zip
fi
printf '%s  %s\n' '6cdca80d5a49a2782c08200a74bdb95579140365fef24dd7c48242d31c3d2991' "$archive" | sha256sum --check
unzip -o "$archive" dprint -d "$directory"
chmod +x "$directory/dprint"
"$directory/dprint" --version
if [[ -n "${GITHUB_PATH:-}" ]]; then printf '%s\n' "$directory" >>"$GITHUB_PATH"; fi
