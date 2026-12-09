#!/bin/sh
set -eu
root=$(git rev-parse --show-toplevel)
cd "$root"
# The shared installer refuses to overwrite unrelated hooks and supports
# partially staged files through its index-based helper.
exec sh deps/dprint-pre-commit/scripts/install.sh --variant=dprint
