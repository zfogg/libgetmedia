#!/usr/bin/env python3
"""Verify pinned tool launchers work in distinct, job-scoped directories."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ToolEnvironmentTest(unittest.TestCase):
    def test_independent_job_paths(self):
        with tempfile.TemporaryDirectory(prefix="getmedia-ci-env-test-") as temporary:
            root = Path(temporary)
            environments = []
            for name in ("first job", "second job"):
                job = root / name
                job.mkdir()
                github_path = job / "github-path"
                github_path.touch()
                env = os.environ.copy()
                env["RUNNER_TEMP"] = str(job)
                env["GITHUB_PATH"] = str(github_path)
                env.pop("PYTHONPATH", None)
                result = subprocess.run(
                    [sys.executable, str(ROOT / "scripts/install-ci-tools.py")],
                    cwd=ROOT,
                    env=env,
                    check=True,
                    text=True,
                    capture_output=True,
                    timeout=180,
                )
                bin_dir = Path(result.stdout.strip())
                self.assertTrue(bin_dir.resolve().is_relative_to(job.resolve()))
                self.assertEqual(
                    github_path.read_text(encoding="utf-8").strip(), str(bin_dir)
                )
                environments.append(bin_dir.parent)
                suffix = ".exe" if os.name == "nt" else ""
                for tool, expected in (
                    ("cmake", "4.5.1"),
                    ("ninja", "1.13.0"),
                    ("uv", "0.13.13"),
                ):
                    version = subprocess.run(
                        [str(bin_dir / (tool + suffix)), "--version"],
                        check=True,
                        text=True,
                        capture_output=True,
                        env=env,
                        timeout=30,
                    ).stdout
                    self.assertIn(expected, version)
            self.assertNotEqual(*environments)


if __name__ == "__main__":
    unittest.main()
