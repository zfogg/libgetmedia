#!/usr/bin/env python3
"""Show statistics for the preferred available compiler cache."""

import shutil
import subprocess
import sys

for tool, option in (("sccache", "--show-stats"), ("ccache", "--show-stats")):
    if shutil.which(tool):
        sys.exit(subprocess.call([tool, option]))
print("Neither sccache nor ccache is available on PATH.", file=sys.stderr)
sys.exit(1)
