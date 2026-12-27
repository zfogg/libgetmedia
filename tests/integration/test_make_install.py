"""Regression tests for Makefile default target, Unix prefix/DESTDIR, and sudo install."""

import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
MAKE = shutil.which("make")


def run_make(*args, env=None, check=True):
    merged_env = os.environ.copy()
    for key in (
        "PREFIX",
        "prefix",
        "DESTDIR",
        "SUDO_USER",
        "SUDO_UID",
        "SUDO_GID",
        "DOAS_USER",
        "UNAME_S",
        "HOMEBREW_PREFIX_CANDIDATE",
    ):
        merged_env.pop(key, None)
    if env:
        merged_env.update(env)
    return subprocess.run(
        [MAKE, *args],
        cwd=ROOT,
        env=merged_env,
        text=True,
        capture_output=True,
        check=check,
    )


def parse_help_option(output: str, name: str) -> str:
    match = re.search(rf"\b{re.escape(name)}=(\S*)", output)
    if not match:
        raise AssertionError(f"Option {name} not found in:\n{output}")
    return match.group(1)


@unittest.skipUnless(
    MAKE and os.name != "nt", "POSIX make tests require GNU Make on Unix"
)
class MakefileInstallTests(unittest.TestCase):
    def test_default_goal_builds_project(self):
        result = run_make("-n", "BUILD_DIR=build/dry-run")
        self.assertIn("build/dry-run", result.stdout)
        self.assertIn("--build", result.stdout)
        self.assertNotIn("Targets:", result.stdout)

    def test_default_prefix_by_platform(self):
        linux = run_make("help", "UNAME_S=Linux")
        self.assertEqual(parse_help_option(linux.stdout, "PREFIX"), "/usr/local")

        with tempfile.TemporaryDirectory() as directory:
            homebrew = Path(directory) / "homebrew"
            homebrew.mkdir()
            macos_brew = run_make(
                "help",
                "UNAME_S=Darwin",
                f"HOMEBREW_PREFIX_CANDIDATE={homebrew}",
            )
            self.assertEqual(
                parse_help_option(macos_brew.stdout, "PREFIX"), str(homebrew)
            )

            missing = Path(directory) / "nonexistent-homebrew"
            macos_no_brew = run_make(
                "help",
                "UNAME_S=Darwin",
                f"HOMEBREW_PREFIX_CANDIDATE={missing}",
            )
            self.assertEqual(
                parse_help_option(macos_no_brew.stdout, "PREFIX"), "/usr/local"
            )

    def test_prefix_and_destdir_precedence(self):
        cases = [
            (["help", "PREFIX=/opt/upper"], {}, "/opt/upper"),
            (["help", "prefix=/opt/lower"], {}, "/opt/lower"),
            (["help"], {"PREFIX": "/env/upper"}, "/env/upper"),
            (["help"], {"prefix": "/env/lower"}, "/env/lower"),
            (
                ["help", "prefix=/cmd/lower"],
                {"PREFIX": "/env/upper"},
                "/cmd/lower",
            ),
            (
                ["help", "PREFIX=/cmd/upper"],
                {"prefix": "/env/lower"},
                "/cmd/upper",
            ),
            (["help", "UNAME_S=Linux"], {"PREFIX": ""}, "/usr/local"),
        ]
        for args, env, expected in cases:
            with self.subTest(args=args, env=env):
                result = run_make(*args, env=env)
                self.assertEqual(parse_help_option(result.stdout, "PREFIX"), expected)

        staged = run_make("help", "DESTDIR=/tmp/stage", "PREFIX=/usr")
        self.assertEqual(parse_help_option(staged.stdout, "DESTDIR"), "/tmp/stage")
        self.assertEqual(parse_help_option(staged.stdout, "PREFIX"), "/usr")

    def test_sudo_install_skips_rebuild_and_uses_cached_cmake(self):
        with tempfile.TemporaryDirectory() as directory:
            temp = Path(directory)
            build_dir = temp / "build"
            build_dir.mkdir()
            (build_dir / "cmake_install.cmake").write_text("# stub\n", encoding="utf-8")

            log_file = temp / "cmake.log"
            fake_cmake = temp / "custom-cmake"
            fake_cmake.write_text(
                f'#!/bin/sh\nprintf "%s|%s\\n" "${{DESTDIR:-}}" "$*" >> "{log_file}"\n',
                encoding="utf-8",
            )
            fake_cmake.chmod(fake_cmake.stat().st_mode | stat.S_IXUSR)
            (build_dir / "CMakeCache.txt").write_text(
                f"CMAKE_COMMAND:INTERNAL={fake_cmake}\n", encoding="utf-8"
            )

            # Simulate sudo's restricted PATH where cmake is not on PATH.
            minimal_bin = temp / "minimal-bin"
            minimal_bin.mkdir()
            for tool in ("sh", "sed", "head", "id", "printf"):
                found = shutil.which(tool)
                if found:
                    (minimal_bin / tool).symlink_to(found)

            result = run_make(
                "install",
                f"BUILD_DIR={build_dir}",
                "PREFIX=/opt/test-prefix",
                "DESTDIR=/tmp/test-stage",
                env={
                    "SUDO_USER": "testuser",
                    "PATH": str(minimal_bin),
                },
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            logged = log_file.read_text(encoding="utf-8").splitlines()
            self.assertEqual(
                logged,
                [
                    f"/tmp/test-stage|--install {build_dir} --prefix /opt/test-prefix",
                ],
            )

    def test_sudo_install_without_build_fails_cleanly(self):
        with tempfile.TemporaryDirectory() as directory:
            missing_build = Path(directory) / "unbuilt"
            result = run_make(
                "install",
                f"BUILD_DIR={missing_build}",
                env={"SUDO_USER": "testuser"},
                check=False,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('Run "make" first', result.stderr)
            self.assertFalse(missing_build.exists())


class UninstallScriptTests(unittest.TestCase):
    def test_uninstall_with_and_without_destdir(self):
        script = ROOT / "scripts" / "uninstall.py"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build_dir = root / "build"
            build_dir.mkdir()

            # Direct prefix install/uninstall.
            prefix = root / "prefix"
            installed = prefix / "bin" / "getmedia"
            installed.parent.mkdir(parents=True)
            installed.write_text("bin", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                f"{installed}\n", encoding="utf-8"
            )
            subprocess.run(
                [
                    sys.executable,
                    str(script),
                    "--build-dir",
                    str(build_dir),
                    "--prefix",
                    str(prefix),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertFalse(installed.exists())

            # Staged DESTDIR install/uninstall (manifest holds un-destdired paths).
            destdir = root / "stage"
            staged_file = destdir / "usr" / "local" / "bin" / "getmedia"
            staged_file.parent.mkdir(parents=True)
            staged_file.write_text("bin", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                "/usr/local/bin/getmedia\n", encoding="utf-8"
            )
            subprocess.run(
                [
                    sys.executable,
                    str(script),
                    "--build-dir",
                    str(build_dir),
                    "--prefix",
                    "/usr/local",
                    "--destdir",
                    str(destdir),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertFalse(staged_file.exists())

            # Path outside prefix must be rejected even with DESTDIR.
            outside = destdir / "etc" / "should-stay"
            outside.parent.mkdir(parents=True)
            outside.write_text("keep", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                "/etc/should-stay\n", encoding="utf-8"
            )
            failed = subprocess.run(
                [
                    sys.executable,
                    str(script),
                    "--build-dir",
                    str(build_dir),
                    "--prefix",
                    "/usr/local",
                    "--destdir",
                    str(destdir),
                ],
                check=False,
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(failed.returncode, 0)
            self.assertTrue(outside.exists())


if __name__ == "__main__":
    unittest.main()
