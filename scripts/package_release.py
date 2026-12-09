#!/usr/bin/env python3
"""Build, test, and package one native release without publishing it."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import tomllib
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def run(
    *command: str,
    cwd: Path = ROOT,
    env: dict[str, str] | None = None,
    capture: bool = False,
) -> str:
    print("+ " + " ".join(command), flush=True)
    result = subprocess.run(
        command, cwd=cwd, env=env, check=True, text=True, capture_output=capture
    )
    return result.stdout if capture else ""


def native_platform() -> tuple[str, str]:
    operating_system = {"Linux": "linux", "Darwin": "macos", "Windows": "windows"}.get(
        platform.system()
    )
    machine = os.environ.get("PROCESSOR_ARCHITEW6432") or platform.machine()
    machine = {
        "amd64": "x86_64",
        "x86_64": "x86_64",
        "aarch64": "arm64",
        "arm64": "arm64",
    }.get(machine.lower())
    if not operating_system or not machine:
        raise ValueError(
            f"unsupported host platform: {platform.system()} {platform.machine()}"
        )
    return operating_system, machine


def check_binary(path: Path, operating_system: str, architecture: str) -> None:
    """Reject an artifact for the wrong target before executing or packaging it."""
    data = path.read_bytes()
    if operating_system == "windows":
        if data[:2] != b"MZ" or len(data) < 64:
            raise ValueError(f"{path} is not a PE executable")
        offset = struct.unpack_from("<I", data, 0x3C)[0]
        if data[offset : offset + 4] != b"PE\0\0":
            raise ValueError(f"{path} has an invalid PE header")
        actual = struct.unpack_from("<H", data, offset + 4)[0]
        expected = {"x86_64": 0x8664, "arm64": 0xAA64}[architecture]
    elif operating_system == "linux":
        if data[:4] != b"\x7fELF" or len(data) < 20 or data[4] != 2:
            raise ValueError(f"{path} is not a 64-bit ELF executable")
        endian = {1: "<", 2: ">"}.get(data[5])
        if endian is None:
            raise ValueError(f"{path} has an unsupported ELF byte order")
        actual = struct.unpack_from(endian + "H", data, 18)[0]
        expected = {"x86_64": 62, "arm64": 183}[architecture]
    else:
        magic = data[:4]
        endian = {b"\xcf\xfa\xed\xfe": "<", b"\xfe\xed\xfa\xcf": ">"}.get(magic)
        if endian is None or len(data) < 8:
            raise ValueError(f"{path} is not a thin 64-bit Mach-O executable")
        actual = struct.unpack_from(endian + "I", data, 4)[0]
        expected = {"x86_64": 0x01000007, "arm64": 0x0100000C}[architecture]
    if actual != expected:
        raise ValueError(
            f"{path} targets machine {actual:#x}, expected {architecture} ({expected:#x})"
        )


def check_linkage(
    path: Path,
    operating_system: str,
    library_name: str,
    shared: bool,
    env: dict[str, str],
) -> None:
    if operating_system == "linux":
        command = ["ldd", str(path)]
    elif operating_system == "macos":
        command = ["otool", "-L", str(path)]
    else:
        command = ["llvm-readobj", "--coff-imports", str(path)]
    if not shutil.which(command[0]):
        raise ValueError(f"{command[0]} is required to verify native linkage")
    result = subprocess.run(
        command, env=env, capture_output=True, text=True, check=True
    )
    if operating_system == "windows":
        dependencies = re.findall(r"^\s*Name:\s*(\S+)", result.stdout, re.MULTILINE)
    elif operating_system == "macos":
        dependencies = [
            line.strip().split(" ", 1)[0]
            for line in result.stdout.splitlines()[1:]
            if line.strip()
        ]
    else:
        dependencies = [
            line.strip().split(" ", 1)[0]
            for line in result.stdout.splitlines()
            if line.strip()
        ]
    found = any(
        library_name.lower() in dependency.lower() for dependency in dependencies
    )
    if found != shared:
        raise ValueError(
            f"unexpected native linkage for {path}: expected {'shared' if shared else 'static'}"
        )


def add_binding_sources(stage: Path) -> None:
    for language in ("rust", "go", "python"):
        source = ROOT / "ffi" / language
        if not source.is_dir():
            continue
        for path in source.rglob("*"):
            relative = path.relative_to(source)
            if any(
                part
                in {"target", "build", ".git", "__pycache__", ".venv", ".pytest_cache"}
                for part in relative.parts
            ):
                continue
            if path.is_symlink():
                raise ValueError(f"refusing to package a binding symlink: {path}")
            if path.is_file():
                destination = stage / "ffi" / language / relative
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(path, destination)


def package_crates(
    stage: Path, cache_build: Path, version: str, env: dict[str, str]
) -> None:
    workspace = ROOT / "ffi/rust"
    if not (workspace / "Cargo.toml").is_file():
        return
    config = tomllib.loads((workspace / "Cargo.toml").read_text(encoding="utf-8"))
    members = config["workspace"]["members"]
    packages = []
    for member in members:
        manifest = tomllib.loads(
            (workspace / member / "Cargo.toml").read_text(encoding="utf-8")
        )
        package = manifest["package"]
        if package["version"] != version:
            raise ValueError(
                f"Rust package {package['name']} version does not match {version}"
            )
        packages.append((member, package))
    sys_packages = [
        (member, package) for member, package in packages if "links" in package
    ]
    if len(sys_packages) != 1:
        raise ValueError(
            "the Rust workspace must contain exactly one native sys package"
        )
    sys_member, sys_package = sys_packages[0]
    cargo_env = env.copy()
    cargo_env["CARGO_TARGET_DIR"] = str(cache_build / "rust-packages")
    # A local patch lets Cargo package the safe crate before its sys dependency
    # exists in a public registry. It is not embedded in the resulting crate.
    patch = f"patch.crates-io.{json.dumps(sys_package['name'])}.path={json.dumps(sys_member)}"
    for _, package in packages:
        run(
            "cargo",
            "package",
            "--locked",
            "--offline",
            "--allow-dirty",
            "--no-verify",
            "--package",
            package["name"],
            "--config",
            patch,
            cwd=workspace,
            env=cargo_env,
        )
        archive = (
            Path(cargo_env["CARGO_TARGET_DIR"])
            / "package"
            / f"{package['name']}-{version}.crate"
        )
        if not archive.is_file():
            raise ValueError(f"Cargo did not produce {archive}")
        destination = stage / "ffi/rust/crates" / archive.name
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(archive, destination)


def write_archive(stage: Path, output: Path, name: str) -> None:
    epoch = min(
        max(int(os.environ.get("SOURCE_DATE_EPOCH", "315532800")), 315532800),
        4354819198,
    )
    date = time.gmtime(epoch)[:6]
    output.mkdir(parents=True, exist_ok=True)
    destination = output / f"{name}.zip"
    with tempfile.NamedTemporaryFile(
        prefix=".release-", suffix=".zip", dir=output, delete=False
    ) as temporary:
        temporary_path = Path(temporary.name)
    try:
        with zipfile.ZipFile(
            temporary_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9
        ) as archive:
            for path in sorted(stage.rglob("*")):
                if not path.is_file():
                    continue
                info = zipfile.ZipInfo(
                    f"{name}/{path.relative_to(stage).as_posix()}", date_time=date
                )
                info.create_system = 3
                info.external_attr = ((path.stat().st_mode & 0o777) | 0o100000) << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                archive.writestr(info, path.read_bytes())
        digest = hashlib.sha256(temporary_path.read_bytes()).hexdigest()
        if destination.exists():
            existing = hashlib.sha256(destination.read_bytes()).hexdigest()
            if existing != digest:
                raise ValueError(
                    f"refusing to replace different existing archive: {destination}"
                )
        else:
            try:
                os.link(temporary_path, destination)
            except FileExistsError:
                if hashlib.sha256(destination.read_bytes()).hexdigest() != digest:
                    raise ValueError(
                        f"refusing to replace concurrently created archive: {destination}"
                    ) from None
        checksum = output / f"{name}.zip.sha256"
        expected = f"{digest}  {destination.name}\n"
        if checksum.exists() and checksum.read_text(encoding="utf-8") != expected:
            raise ValueError(
                f"refusing to replace different existing checksum: {checksum}"
            )
        if not checksum.exists():
            with checksum.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(expected)
        print(f"Prepared release archive: {destination}\nSHA256 {digest}", flush=True)
    finally:
        temporary_path.unlink(missing_ok=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    host_os, host_arch = native_platform()
    parser.add_argument("--os", choices=("linux", "macos", "windows"), default=host_os)
    parser.add_argument("--arch", choices=("x86_64", "arm64"), default=host_arch)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if native_platform() != (args.os, args.arch):
        raise ValueError(
            f"release validation requires a native {args.os}/{args.arch} runner; host is {native_platform()}"
        )
    version = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)", version):
        raise ValueError(f"invalid stable semantic version: {version}")
    if (
        os.environ.get("GITHUB_REF_TYPE") == "tag"
        and os.environ.get("GITHUB_REF_NAME") != f"v{version}"
    ):
        raise ValueError("release tag and VERSION disagree")
    cmake_text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(
        r"\bproject\s*\(\s*[^\s)]+\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)",
        cmake_text,
        re.IGNORECASE,
    )
    if not match or match.group(1) != version:
        raise ValueError("CMake project version and VERSION disagree")
    identity = tomllib.loads(
        (ROOT / ".raplace/project.toml").read_text(encoding="utf-8")
    )["value"]
    if identity["project_version"] != version:
        raise ValueError("Raplace project version and VERSION disagree")
    python_manifest = ROOT / "ffi/python/pyproject.toml"
    if (
        python_manifest.is_file()
        and tomllib.loads(python_manifest.read_text(encoding="utf-8"))["project"][
            "version"
        ]
        != version
    ):
        raise ValueError("Python package version and VERSION disagree")
    library_name = identity["library_name"]
    build = ROOT / "build" / f"release-{args.os}-{args.arch}"
    build.mkdir(parents=True, exist_ok=True)
    configure = [
        "cmake",
        "-S",
        str(ROOT),
        "-B",
        str(build),
        "-G",
        "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=" + os.environ.get("CXX_TEMPLATE_RELEASE_CC", "clang"),
        "-DCMAKE_CXX_COMPILER=" + os.environ.get("CXX_TEMPLATE_RELEASE_CXX", "clang++"),
        "-DCXX_TEMPLATE_BUILD_SHARED=ON",
        "-DCXX_TEMPLATE_BUILD_STATIC=ON",
        "-DCXX_TEMPLATE_BUILD_CLI=ON",
        "-DCXX_TEMPLATE_BUILD_TESTS=ON",
        "-DCXX_TEMPLATE_WARNINGS_AS_ERRORS=ON",
        "-DCXX_TEMPLATE_BUILD_RUST="
        + ("ON" if (ROOT / "ffi/rust/Cargo.toml").is_file() else "OFF"),
        "-DCXX_TEMPLATE_BUILD_GO="
        + ("ON" if (ROOT / "ffi/go/go.mod").is_file() else "OFF"),
        "-DCXX_TEMPLATE_BUILD_PYTHON="
        + ("ON" if (ROOT / "ffi/python/pyproject.toml").is_file() else "OFF"),
    ]
    if os.environ.get("RAPLACE_EXECUTABLE"):
        configure.append("-DRAPLACE_EXECUTABLE=" + os.environ["RAPLACE_EXECUTABLE"])
    run(*configure)
    run("cmake", "--build", str(build), "--parallel")
    run(
        "ctest",
        "--test-dir",
        str(build),
        "--output-on-failure",
        "--output-junit",
        str(build / "junit.xml"),
    )
    executable = identity["cli_name"] + (".exe" if args.os == "windows" else "")
    check_binary(build / executable, args.os, args.arch)
    if run(str(build / executable), "--nth", "10", capture=True).strip() != "29":
        raise ValueError("release CLI produced an unexpected result")
    if not run(str(build / executable), "--version", capture=True).startswith(version):
        raise ValueError("release CLI version and VERSION disagree")
    check_linkage(build / executable, args.os, library_name, False, os.environ.copy())
    with tempfile.TemporaryDirectory(prefix="release-stage-", dir=build) as directory:
        stage = Path(directory).resolve()
        if not stage.is_relative_to(build.resolve()):
            raise ValueError("release staging directory escaped the build directory")
        run("cmake", "--install", str(build), "--prefix", str(stage))
        for file in ("README.md", "LICENSE", "NOTICE", "VERSION"):
            shutil.copy2(ROOT / file, stage / file)
        add_binding_sources(stage)
        # Use the configured cache rather than guessing the target platform.
        cache_entry = next(
            (
                line.split("=", 1)[1]
                for line in (build / "CMakeCache.txt")
                .read_text(encoding="utf-8")
                .splitlines()
                if line.startswith("DEPENDENCY_CACHE_EFFECTIVE_BUILD_DIR:INTERNAL=")
            ),
            None,
        )
        if not cache_entry:
            raise ValueError("configured dependency build cache is missing")
        cache_build = Path(cache_entry)
        package_crates(stage, cache_build, version, os.environ.copy())
        name = f"{identity['repository_name']}-v{version}-{args.os}-{args.arch}"
        write_archive(stage, args.output.resolve(), name)
        with tempfile.TemporaryDirectory(
            prefix="release-consume-", dir=build
        ) as extracted_dir:
            extracted = Path(extracted_dir).resolve()
            if not extracted.is_relative_to(build.resolve()):
                raise ValueError(
                    "release consumer directory escaped the build directory"
                )
            with zipfile.ZipFile(args.output.resolve() / f"{name}.zip") as archive:
                if archive.testzip() is not None:
                    raise ValueError("release ZIP failed its integrity check")
                for entry in archive.infolist():
                    member = PurePosixPath(entry.filename)
                    if (
                        member.is_absolute()
                        or ".." in member.parts
                        or not member.parts
                        or member.parts[0] != name
                    ):
                        raise ValueError(f"unsafe release ZIP path: {entry.filename}")
                archive.extractall(extracted)
            prefix = extracted / name
            consumer_env = os.environ.copy()
            for variable in ("PATH", "LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH"):
                consumer_env[variable] = (
                    str(prefix / ("bin" if args.os == "windows" else "lib"))
                    + os.pathsep
                    + consumer_env.get(variable, "")
                )
            for linkage in ("static", "shared"):
                consumer = build / f"consumer-{linkage}"
                run(
                    "cmake",
                    "-S",
                    str(ROOT / "tests/cmake-consumer"),
                    "-B",
                    str(consumer),
                    "-G",
                    "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release",
                    "-DCMAKE_C_COMPILER="
                    + os.environ.get("CXX_TEMPLATE_RELEASE_CC", "clang"),
                    "-DCMAKE_PREFIX_PATH=" + str(prefix),
                    "-DCONSUMER_LINKAGE=" + linkage,
                )
                run("cmake", "--build", str(consumer), "--parallel")
                consumer_executable = consumer / (
                    "consumer.exe" if args.os == "windows" else "consumer"
                )
                run(str(consumer_executable), env=consumer_env)
                check_linkage(
                    consumer_executable,
                    args.os,
                    library_name,
                    linkage == "shared",
                    consumer_env,
                )
        print(f"Validated consumers from {name}.zip", flush=True)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        print(f"release validation: {exc}", file=sys.stderr)
        sys.exit(1)
