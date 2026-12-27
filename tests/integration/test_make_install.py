"""Regression tests for Makefile default target, build modes, Unix/Windows prefix/DESTDIR, and sudo install."""

import importlib.util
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
        "CMAKE_INSTALL_PREFIX",
        "DESTDIR",
        "DEBUG",
        "RELEASE",
        "BUILD_TYPE",
        "SUDO_USER",
        "SUDO_UID",
        "SUDO_GID",
        "DOAS_USER",
        "UNAME_S",
        "UNAME_M",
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

    def test_debug_and_release_flags(self):
        debug = run_make("help", "DEBUG=1")
        self.assertEqual(parse_help_option(debug.stdout, "BUILD_TYPE"), "Debug")
        self.assertEqual(parse_help_option(debug.stdout, "DEBUG"), "1")
        self.assertEqual(parse_help_option(debug.stdout, "RELEASE"), "0")

        release = run_make("help", "RELEASE=1")
        self.assertEqual(parse_help_option(release.stdout, "BUILD_TYPE"), "Release")
        self.assertEqual(parse_help_option(release.stdout, "DEBUG"), "0")
        self.assertEqual(parse_help_option(release.stdout, "RELEASE"), "1")

        debug_zero = run_make("help", "DEBUG=0")
        self.assertEqual(parse_help_option(debug_zero.stdout, "BUILD_TYPE"), "Release")

        release_zero = run_make("help", "RELEASE=0")
        self.assertEqual(parse_help_option(release_zero.stdout, "BUILD_TYPE"), "Debug")

        consistent = run_make("help", "DEBUG=0", "RELEASE=1")
        self.assertEqual(parse_help_option(consistent.stdout, "BUILD_TYPE"), "Release")

        for bad_args in (
            ("DEBUG=1", "RELEASE=1"),
            ("DEBUG=0", "RELEASE=0"),
            ("DEBUG=2",),
            ("RELEASE=yes",),
        ):
            with self.subTest(bad_args=bad_args):
                failed = run_make("help", *bad_args, check=False)
                self.assertNotEqual(failed.returncode, 0)

    def test_default_prefix_by_platform_and_privilege(self):
        # Non-sudo Unix defaults to $HOME/.local
        non_sudo_linux = run_make("help", "UNAME_S=Linux", env={"HOME": "/home/tester"})
        self.assertEqual(
            parse_help_option(non_sudo_linux.stdout, "PREFIX"), "/home/tester/.local"
        )

        # Sudo Linux defaults to /usr
        sudo_linux = run_make("help", "UNAME_S=Linux", env={"SUDO_USER": "tester"})
        self.assertEqual(parse_help_option(sudo_linux.stdout, "PREFIX"), "/usr")

        # Sudo macOS ARM vs Intel
        with tempfile.TemporaryDirectory() as directory:
            homebrew = Path(directory) / "homebrew"
            homebrew.mkdir()
            macos_brew = run_make(
                "help",
                "UNAME_S=Darwin",
                "UNAME_M=arm64",
                f"HOMEBREW_PREFIX_CANDIDATE={homebrew}",
                env={"SUDO_USER": "tester"},
            )
            self.assertEqual(
                parse_help_option(macos_brew.stdout, "PREFIX"), str(homebrew)
            )

            missing = Path(directory) / "nonexistent-homebrew"
            macos_intel = run_make(
                "help",
                "UNAME_S=Darwin",
                "UNAME_M=x86_64",
                f"HOMEBREW_PREFIX_CANDIDATE={missing}",
                env={"SUDO_USER": "tester"},
            )
            self.assertEqual(
                parse_help_option(macos_intel.stdout, "PREFIX"), "/usr/local"
            )

        # Windows requires explicit PREFIX for install
        win_missing = run_make("install", "UNAME_S=Windows_NT", check=False)
        self.assertNotEqual(win_missing.returncode, 0)
        self.assertIn("PREFIX is required on Windows", win_missing.stderr)

        # Windows rejects DESTDIR staging on install and uninstall
        for target in ("install", "uninstall"):
            with self.subTest(target=target):
                win_staged = run_make(
                    target,
                    "UNAME_S=Windows_NT",
                    "PREFIX=C:/install",
                    "DESTDIR=C:/stage",
                    check=False,
                )
                self.assertNotEqual(win_staged.returncode, 0)
                self.assertIn(
                    "DESTDIR staging is not supported on Windows",
                    win_staged.stderr,
                )

    def test_prefix_and_destdir_precedence(self):
        cases = [
            (["help", "PREFIX=/opt/upper"], {}, "/opt/upper"),
            (["help", "prefix=/opt/lower"], {}, "/opt/lower"),
            (["help", "CMAKE_INSTALL_PREFIX=/opt/cmake"], {}, "/opt/cmake"),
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
            (
                ["help", "UNAME_S=Linux"],
                {"PREFIX": "", "HOME": "/home/tester"},
                "/home/tester/.local",
            ),
            (
                ["help", "UNAME_S=Linux"],
                {"PREFIX": "", "SUDO_USER": "tester"},
                "/usr",
            ),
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
            (build_dir / "install_manifest.txt").write_text(
                "/opt/test-prefix/bin/getmedia\n"
                "/opt/test-prefix/lib/libgetmedia.so.0.1.0\n"
                "/opt/test-prefix/lib/pkgconfig/libgetmedia.pc\n",
                encoding="utf-8",
            )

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
            self.assertIn("Install prefix: /opt/test-prefix", result.stdout)
            self.assertIn("Staging DESTDIR: /tmp/test-stage", result.stdout)
            self.assertIn("/tmp/test-stage/opt/test-prefix/bin/getmedia", result.stdout)
            self.assertIn(
                "/tmp/test-stage/opt/test-prefix/lib/libgetmedia.so.0.1.0",
                result.stdout,
            )
            self.assertNotIn("libgetmedia.pc", result.stdout)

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


def load_uninstall_module(script: Path):
    prev_dont_write = sys.dont_write_bytecode
    sys.dont_write_bytecode = True
    try:
        spec = importlib.util.spec_from_file_location("libgetmedia_uninstall", script)
        assert spec is not None and spec.loader is not None
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.dont_write_bytecode = prev_dont_write


class UninstallScriptTests(unittest.TestCase):
    SCRIPT = ROOT / "scripts" / "uninstall.py"

    def run_uninstall(self, *args, check=True):
        return subprocess.run(
            [sys.executable, str(self.SCRIPT), *args],
            check=check,
            capture_output=True,
            text=True,
        )

    def test_direct_prefix_uninstall_and_outside_rejection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build_dir = root / "build"
            build_dir.mkdir()

            # Direct prefix install/uninstall works on both Unix and Windows.
            prefix = root / "prefix"
            installed = prefix / "bin" / "getmedia"
            installed.parent.mkdir(parents=True)
            installed.write_text("bin", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                f"{installed}\n", encoding="utf-8"
            )
            self.run_uninstall(
                "--build-dir",
                str(build_dir),
                "--prefix",
                str(prefix),
            )
            self.assertFalse(installed.exists())

            # Path outside prefix must be rejected on direct-prefix uninstall.
            outside = root / "outside" / "should-stay"
            outside.parent.mkdir(parents=True)
            outside.write_text("keep", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                f"{outside}\n", encoding="utf-8"
            )
            failed = self.run_uninstall(
                "--build-dir",
                str(build_dir),
                "--prefix",
                str(prefix),
                check=False,
            )
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn("Refusing to remove a path outside", failed.stderr)
            self.assertTrue(outside.exists())

            # Non-absolute manifest entries must be rejected.
            (build_dir / "install_manifest.txt").write_text(
                "bin/getmedia\n", encoding="utf-8"
            )
            non_abs = self.run_uninstall(
                "--build-dir",
                str(build_dir),
                "--prefix",
                str(prefix),
                check=False,
            )
            self.assertNotEqual(non_abs.returncode, 0)
            self.assertIn("Refusing to remove a non-absolute path", non_abs.stderr)

    @unittest.skipIf(os.name == "nt", "DESTDIR staging is Unix-only")
    def test_unix_destdir_uninstall_and_outside_rejection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build_dir = root / "build"
            build_dir.mkdir()

            # Staged DESTDIR install/uninstall (manifest holds un-destdired paths).
            destdir = root / "stage"
            staged_file = destdir / "usr" / "local" / "bin" / "getmedia"
            staged_file.parent.mkdir(parents=True)
            staged_file.write_text("bin", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                "/usr/local/bin/getmedia\n", encoding="utf-8"
            )
            self.run_uninstall(
                "--build-dir",
                str(build_dir),
                "--prefix",
                "/usr/local",
                "--destdir",
                str(destdir),
            )
            self.assertFalse(staged_file.exists())

            # Path outside prefix must be rejected even with DESTDIR.
            outside = destdir / "etc" / "should-stay"
            outside.parent.mkdir(parents=True)
            outside.write_text("keep", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                "/etc/should-stay\n", encoding="utf-8"
            )
            failed = self.run_uninstall(
                "--build-dir",
                str(build_dir),
                "--prefix",
                "/usr/local",
                "--destdir",
                str(destdir),
                check=False,
            )
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn("Refusing to remove a path outside", failed.stderr)
            self.assertTrue(outside.exists())

            # Relative PREFIX with DESTDIR must be rejected.
            rel_failed = self.run_uninstall(
                "--build-dir",
                str(build_dir),
                "--prefix",
                "usr/local",
                "--destdir",
                str(destdir),
                check=False,
            )
            self.assertNotEqual(rel_failed.returncode, 0)
            self.assertIn(
                "PREFIX must be absolute when DESTDIR is set", rel_failed.stderr
            )

    def test_windows_destdir_staging_is_rejected(self):
        module = load_uninstall_module(self.SCRIPT)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build_dir = root / "build"
            build_dir.mkdir()
            prefix = root / "prefix"
            destdir = root / "stage"
            staged_file = destdir / "usr" / "local" / "bin" / "getmedia"
            staged_file.parent.mkdir(parents=True)
            staged_file.write_text("bin", encoding="utf-8")
            (build_dir / "install_manifest.txt").write_text(
                f"{prefix / 'bin' / 'getmedia'}\n", encoding="utf-8"
            )

            for prefix_arg in (str(prefix), "/usr/local"):
                with self.subTest(mode="module", prefix=prefix_arg):
                    with self.assertRaises(SystemExit) as ctx:
                        module.uninstall(
                            build_dir,
                            prefix_arg,
                            str(destdir),
                            is_windows=True,
                        )
                    self.assertIn(
                        "DESTDIR staging is not supported on Windows",
                        str(ctx.exception),
                    )
                    self.assertTrue(staged_file.exists())

                if os.name == "nt":
                    with self.subTest(mode="cli", prefix=prefix_arg):
                        failed = self.run_uninstall(
                            "--build-dir",
                            str(build_dir),
                            "--prefix",
                            prefix_arg,
                            "--destdir",
                            str(destdir),
                            check=False,
                        )
                        self.assertNotEqual(failed.returncode, 0)
                        self.assertIn(
                            "DESTDIR staging is not supported on Windows",
                            failed.stderr,
                        )
                        self.assertTrue(staged_file.exists())


if __name__ == "__main__":
    unittest.main()
