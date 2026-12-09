#!/usr/bin/env python3
"""Initialize a clean template checkout without touching untracked work."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
SCRIPT = "scripts/init-project.py"
MARKER = ".template-initialized.json"
MANIFEST = ".template-manifest.json"
GO_KEYWORDS = set(
    "break default func interface select case defer go map struct chan else goto package switch const fallthrough if range type continue for import return var".split()
)


def git(*args: str) -> str:
    return subprocess.run(
        ["git", "-C", str(ROOT), *args], check=True, capture_output=True, text=True
    ).stdout


def slug(value: str, what: str) -> str:
    if not re.fullmatch(r"[a-z][a-z0-9]*(?:[-_][a-z0-9]+)*", value):
        raise ValueError(
            f"{what} must start with a lowercase letter and contain lowercase letters, digits, hyphens, or underscores"
        )
    return value


def arguments() -> argparse.Namespace:
    env = os.environ
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--project-name",
        default=env.get("PROJECT_NAME"),
        required=not env.get("PROJECT_NAME"),
    )
    parser.add_argument(
        "--owner",
        default=env.get("PROJECT_OWNER"),
        required=not env.get("PROJECT_OWNER"),
    )
    parser.add_argument("--repository", default=env.get("REPOSITORY_NAME"))
    parser.add_argument(
        "--description",
        default=env.get("PROJECT_DESCRIPTION") or "A native C and C++ project",
    )
    parser.add_argument("--version", default=env.get("PROJECT_VERSION") or "0.1.0")
    parser.add_argument("--symbol-prefix", default=env.get("SYMBOL_PREFIX"))
    parser.add_argument("--library-name", default=env.get("LIBRARY_NAME"))
    parser.add_argument("--cli-name", default=env.get("CLI_NAME"))
    parser.add_argument("--rust-package", default=env.get("RUST_PACKAGE"))
    parser.add_argument("--rust-sys-package", default=env.get("RUST_SYS_PACKAGE"))
    parser.add_argument("--go-module", default=env.get("GO_MODULE"))
    parser.add_argument("--go-package", default=env.get("GO_PACKAGE"))
    parser.add_argument(
        "--without-rust", action="store_true", default=env.get("WITHOUT_RUST") == "1"
    )
    parser.add_argument(
        "--without-go", action="store_true", default=env.get("WITHOUT_GO") == "1"
    )
    parser.add_argument(
        "--without-python",
        action="store_true",
        default=env.get("WITHOUT_PYTHON") == "1",
    )
    parser.add_argument(
        "--dry-run", action="store_true", default=env.get("DRY_RUN") == "1"
    )
    a = parser.parse_args()
    a.project_name = slug(a.project_name, "project name")
    a.repository = slug(a.repository or a.project_name, "repository name")
    if not re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?", a.owner):
        raise ValueError("owner must be a valid GitHub account or organization name")
    if not re.fullmatch(
        r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)", a.version
    ):
        raise ValueError(
            "initial version must be a stable semantic version such as 1.2.3"
        )
    if not a.description or any(c in a.description for c in "\r\n\x00"):
        raise ValueError("description must be a nonempty single line")
    a.symbol_prefix = a.symbol_prefix or a.project_name.replace("-", "_")
    if not re.fullmatch(r"[a-z][a-z0-9_]*", a.symbol_prefix):
        raise ValueError(
            "symbol prefix must be a lowercase C identifier beginning with a letter"
        )
    a.library_name = slug(a.library_name or a.project_name, "library name")
    a.cli_name = slug(a.cli_name or a.project_name, "CLI name")
    a.rust_package = slug(a.rust_package or a.project_name, "Rust package")
    a.rust_sys_package = slug(
        a.rust_sys_package or f"{a.rust_package}-sys", "Rust sys package"
    )
    if a.rust_package.replace("-", "_") == a.rust_sys_package.replace("-", "_"):
        raise ValueError(
            "Rust package and sys package must have distinct crate identifiers"
        )
    a.go_module = a.go_module or f"github.com/{a.owner}/{a.repository}/ffi/go"
    if (
        not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._~/-]*", a.go_module)
        or "." not in a.go_module.split("/")[0]
        or "//" in a.go_module
        or a.go_module.endswith("/")
    ):
        raise ValueError(
            "Go module must be an absolute module path such as github.com/owner/repo/ffi/go"
        )
    a.go_package = a.go_package or a.project_name.replace("-", "_")
    if (
        not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", a.go_package)
        or a.go_package in GO_KEYWORDS
        or a.go_package == "_"
    ):
        raise ValueError("Go package must be a valid non-keyword Go identifier")
    return a


def tracked_files() -> list[str]:
    output = subprocess.run(
        ["git", "-C", str(ROOT), "ls-files", "--stage", "-z"],
        check=True,
        capture_output=True,
    ).stdout
    files = []
    for entry in output.split(b"\0"):
        if not entry:
            continue
        metadata, name = entry.split(b"\t", 1)
        mode, _, stage = metadata.decode("ascii").split()
        if stage != "0":
            raise ValueError("resolve the Git index before initialization")
        if mode == "160000":
            continue
        if mode == "120000":
            raise ValueError(f"tracked symlink is not supported: {os.fsdecode(name)}")
        files.append(os.fsdecode(name).replace("\\", "/"))
    return files


def fingerprint(path: Path) -> str:
    data = path.read_bytes()
    if b"\0" not in data:
        try:
            data.decode("utf-8")
            data = data.replace(b"\r\n", b"\n")
        except UnicodeDecodeError:
            pass
    return hashlib.sha256(data).hexdigest()


def assert_removable(directory: str, tracked: set[str]) -> None:
    path = ROOT / directory
    if not path.exists():
        return
    for item in path.rglob("*"):
        rel = item.relative_to(ROOT).as_posix()
        if item.is_symlink() or (item.is_file() and rel not in tracked):
            raise ValueError(
                f"cannot remove {directory}: {rel} is not a tracked template file"
            )


def rewrite(path: str, text: str, a: argparse.Namespace) -> str:
    if path == ".raplace/project.toml":
        values = {
            "project_name": a.project_name,
            "repository_owner": a.owner,
            "repository_name": a.repository,
            "project_description": a.description,
            "project_version": a.version,
            "symbol_prefix": a.symbol_prefix,
            "library_name": a.library_name,
            "cli_name": a.cli_name,
            "rust_package": a.rust_package,
            "rust_sys_package": a.rust_sys_package,
            "go_module": a.go_module,
            "go_package": a.go_package,
            "rust_enabled": not a.without_rust,
            "go_enabled": not a.without_go,
            "python_enabled": not a.without_python,
        }
        return "[value]\n" + "".join(
            f"{key} = {json.dumps(value, ensure_ascii=False)}\n"
            for key, value in values.items()
        )
    # Protect distinct identities before applying the general substitutions.
    protected: list[tuple[str, str]] = []

    def protect(old: str, new: str) -> None:
        nonlocal text
        token = f"\x00{len(protected)}\x00"
        if old in text:
            text = text.replace(old, token)
            protected.append((token, new))

    protect("github.com/zfogg/cxx-template/ffi/go", a.go_module)
    protect(
        "https://zfogg.github.io/cxx-template/",
        f"https://{a.owner}.github.io/{a.repository}/",
    )
    protect("zfogg/cxx-template", f"{a.owner}/{a.repository}")
    if path == "README.md":
        section = re.search(
            r"<!-- TEMPLATE_SETUP_START -->.*?<!-- TEMPLATE_SETUP_END -->",
            text,
            re.DOTALL,
        )
        if not section:
            raise ValueError("template README setup section is missing")
        protect(
            section.group(),
            f"## Setup\n\nClone [the repository](https://github.com/{a.owner}/{a.repository}) with submodules, then run `make setup`.\n",
        )
        protect("# cxx-template", f"# {a.project_name}")
        protect("`cxx-template` executable", f"`{a.cli_name}` executable")
        for option in ("--nth", "--to-nth", "--version"):
            protect(f"cxx-template {option}", f"{a.cli_name} {option}")
    if path == "docs/cxx.md":
        protect("`cxx-template` CLI", f"`{a.cli_name}` CLI")
    if path == "docs/design.md":
        section = re.search(
            r"The template identity is .*?adapts these names for a new project\.",
            text,
            re.DOTALL,
        )
        if not section:
            raise ValueError("template design identity section is missing")
        protect(
            section.group(),
            f"The repository is `{a.owner}/{a.repository}`. The CMake project is `{a.project_name}`, the CLI is `{a.cli_name}`, and the library artifact is `{a.library_name}`. The Rust packages are `{a.rust_package}` and `{a.rust_sys_package}`. The build targets are `lib{a.repository}` and `lib{a.repository}-static`, with installed aliases `{a.repository}::shared` and `{a.repository}::static`. The public header is `include/{a.repository}/lib.h`, the C symbol prefix is `{a.symbol_prefix}_`, and the macro prefix is `{a.symbol_prefix.upper()}_`. The Go module is `{a.go_module}` and the Pages URL is `https://{a.owner}.github.io/{a.repository}/`.",
        )
    if path == "CMakeLists.txt":
        protect("project(\n  cxx-template\n", f"project(\n  {a.project_name}\n")
        protect(
            'DESCRIPTION "Reusable native C and C++ project template"',
            "DESCRIPTION "
            + json.dumps(a.description, ensure_ascii=False).replace("$", "\\$"),
        )
        protect(
            'CXX_TEMPLATE_LIBRARY_NAME "cxx-template"',
            f'CXX_TEMPLATE_LIBRARY_NAME "{a.library_name}"',
        )
        protect(
            'CXX_TEMPLATE_CLI_NAME "cxx-template"',
            f'CXX_TEMPLATE_CLI_NAME "{a.cli_name}"',
        )
    if path == "docs/site.json":
        protect('"name": "cxx-template"', f'"name": {json.dumps(a.project_name)}')
        protect('"package": "cxx-template"', f'"package": {json.dumps(a.rust_package)}')
        protect(
            '"description": "A reusable native C and C++ project template with a prime sieve example."',
            f'"description": {json.dumps(a.description, ensure_ascii=False)}',
        )
        protect("cxx_template/", a.rust_package.replace("-", "_") + "/")
    if path == "docs/docs-native.pc.in":
        protect("-lcxx-template", f"-l{a.library_name}")
    if path == "src/cli/main.cpp":
        protect("Usage: cxx-template", f"Usage: {a.cli_name}")
    if path.startswith("ffi/rust/"):
        protect("cxx_template_sys", a.rust_sys_package.replace("-", "_"))
        if path.endswith("build.rs"):
            protect('"cxx-template-static"', f'"{a.library_name}-static"')
            protect('"cxx-template"', f'"{a.library_name}"')
            protect("dylib=cxx-template", f"dylib={a.library_name}")
        if path.endswith("Cargo.toml") or path.endswith("Cargo.lock"):
            if path.endswith("cxx-template-sys/Cargo.toml"):
                protect('links = "cxx-template"', f'links = "{a.library_name}"')
            protect("cxx-template-sys", a.rust_sys_package)
            protect("cxx-template", a.rust_package)
    if path.startswith("ffi/go/") and path.endswith(".go"):
        text = re.sub(r"(?m)^package prime$", f"package {a.go_package}", text)
        text = text.replace("Package prime ", f"Package {a.go_package} ")
    if path.startswith("ffi/python/"):
        protect('"cxx-template.dll"', f'"{a.library_name}.dll"')
        protect('"libcxx-template.dll"', f'"lib{a.library_name}.dll"')
        protect('"libcxx-template.dylib"', f'"lib{a.library_name}.dylib"')
        protect('"libcxx-template.so"', f'"lib{a.library_name}.so"')
        protect('find_library("cxx-template")', f'find_library("{a.library_name}")')
    text = text.replace("CXX_TEMPLATE", a.symbol_prefix.upper())
    text = text.replace("cxx_template", a.symbol_prefix)
    text = text.replace("cxx-template", a.repository)
    text = text.replace("0.5.0", a.version)
    for token, replacement in protected:
        # Values may themselves contain the default identity, so restore last.
        text = text.replace(
            token, replacement.replace("CXX_TEMPLATE", a.symbol_prefix.upper())
        )
    return text


def destination(path: str, a: argparse.Namespace) -> str:
    parts = list(PurePosixPath(path).parts)
    if (
        len(parts) >= 4
        and parts[:3] == ["ffi", "python", "src"]
        and parts[3] == "cxx_template"
    ):
        parts[3] = a.symbol_prefix
        return "/".join(parts)
    if len(parts) >= 3 and parts[:2] == ["ffi", "rust"]:
        if parts[2] == "cxx-template-sys":
            parts[2] = a.rust_sys_package
        elif parts[2] == "cxx-template":
            parts[2] = a.rust_package
        return "/".join(parts)
    return "/".join(part.replace("cxx-template", a.repository) for part in parts)


def main() -> int:
    a = arguments()
    if (ROOT / MARKER).exists():
        raise ValueError(
            "this project was already initialized; use a separate migration for later renames"
        )
    if not a.dry_run and git(
        "status", "--porcelain", "--untracked-files=all", "--ignore-submodules=none"
    ):
        raise ValueError(
            "commit or remove tracked and untracked changes before initialization"
        )
    tracked = set(tracked_files())
    manifest_path = ROOT / MANIFEST
    if MANIFEST not in tracked or not manifest_path.is_file():
        raise ValueError(
            "the template manifest is missing; initialize from an intact template checkout"
        )
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("format") != 1 or not isinstance(manifest.get("files"), dict):
        raise ValueError("the template manifest is invalid")
    files = sorted(manifest["files"])
    for path in files:
        if (
            path not in tracked
            or not (ROOT / path).is_file()
            or fingerprint(ROOT / path) != manifest["files"][path]
        ):
            raise ValueError(f"template file has been customized or is missing: {path}")
    tracked = set(files)
    if a.without_rust:
        assert_removable("ffi/rust", tracked)
    if a.without_go:
        assert_removable("ffi/go", tracked)
    if a.without_python:
        assert_removable("ffi/python", tracked)
    changes: dict[str, tuple[str, bytes, int] | None] = {MANIFEST: None}
    destinations = set()
    for path in files:
        if path == SCRIPT:
            continue
        if (
            (a.without_rust and path.startswith("ffi/rust/"))
            or (a.without_go and path.startswith("ffi/go/"))
            or (a.without_python and path.startswith("ffi/python/"))
        ):
            changes[path] = None
            continue
        source = ROOT / path
        if not source.is_file() or source.is_symlink():
            raise ValueError(f"tracked file is missing or a symlink: {path}")
        before = source.read_bytes()
        try:
            text = before.decode("utf-8")
            crlf = b"\r\n" in before and before.replace(b"\r\n", b"").count(b"\n") == 0
            if crlf:
                text = text.replace("\r\n", "\n")
        except UnicodeDecodeError:
            text = None
        target = destination(path, a)
        if text is None:
            after = before
        else:
            output_text = rewrite(path, text, a)
            if crlf:
                output_text = output_text.replace("\n", "\r\n")
            after = output_text.encode("utf-8")
        if target in destinations:
            raise ValueError(f"multiple files would be written to {target}")
        destinations.add(target)
        if target != path and (ROOT / target).exists():
            raise ValueError(f"destination already exists: {target}")
        if target != path or after != before:
            changes[path] = (target, after, source.stat().st_mode)
    print(
        f"Initialize {a.owner}/{a.repository} as {a.project_name} ({a.symbol_prefix}), version {a.version}"
    )
    for old, item in sorted(changes.items()):
        print(f"  {old} -> {item[0]}" if item else f"  remove {old}")
    print(f"  create {MARKER}")
    if a.dry_run:
        print("Preview only; no files changed.")
        return 0

    # All collisions and ignored files have been checked before the first write.
    originals = {
        path: ((ROOT / path).read_bytes(), (ROOT / path).stat().st_mode)
        for path in changes
    }
    written: set[str] = set()
    try:
        for old, item in changes.items():
            if item is None:
                (ROOT / old).unlink()
                continue
            target, content, mode = item
            output = ROOT / target
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_bytes(content)
            output.chmod(mode)
            written.add(target)
            if target != old:
                (ROOT / old).unlink()
        metadata = {key: value for key, value in vars(a).items() if key != "dry_run"}
        (ROOT / MARKER).write_text(
            json.dumps(metadata, indent=2) + "\n", encoding="utf-8"
        )
    except Exception:
        for target in written - set(originals):
            (ROOT / target).unlink(missing_ok=True)
        for old, (content, mode) in originals.items():
            output = ROOT / old
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_bytes(content)
            output.chmod(mode)
        raise
    for directory in sorted(
        {(ROOT / p).parent for p in changes}, key=lambda p: len(p.parts), reverse=True
    ):
        while directory != ROOT and directory.is_dir():
            try:
                directory.rmdir()
            except OSError:
                break
            directory = directory.parent
    print("Initialization complete. Review and commit the changes.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        print(f"initialization: {exc}", file=sys.stderr)
        sys.exit(1)
