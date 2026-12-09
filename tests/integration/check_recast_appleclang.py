#!/usr/bin/env python3
"""Check the macOS CI build exercises Recast with strict AppleClang warnings."""

import json
from pathlib import Path
import sys

build = Path(sys.argv[1])
compiler_files = list((build / "CMakeFiles").glob("*/CMakeCCompiler.cmake"))
if len(
    compiler_files
) != 1 or 'set(CMAKE_C_COMPILER_ID "AppleClang")' not in compiler_files[0].read_text(
    encoding="utf-8"
):
    raise SystemExit("macOS regression requires an AppleClang C compiler")
commands = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
transformed = [
    entry
    for entry in commands
    if entry["file"].replace("\\", "/").endswith("/src/lib.c.recast/lib.c")
]
if len(transformed) != 2:
    raise SystemExit(
        f"expected shared and static transformed C sources, found {len(transformed)}"
    )
for entry in transformed:
    command = entry.get("command", " ".join(entry.get("arguments", [])))
    if "-Werror" not in command or "-Wno-gnu-statement-expression" not in command:
        raise SystemExit(f"missing strict warning flags in {command}")
print(
    "AppleClang regression: both Recast targets retain -Werror and accept statement expressions"
)
