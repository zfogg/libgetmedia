#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
cd "$root"
if command -v python3 >/dev/null 2>&1; then
	exec python3 scripts/package_release.py "$@"
fi
exec python scripts/package_release.py "$@"
