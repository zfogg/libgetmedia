"""Regression tests for release artifact reuse and remote-asset checks."""

import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]


def load(name: str, filename: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / "scripts" / filename)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


package = load("package_release", "package_release.py")
publisher = load("publish_release", "publish-release.py")


class ReleaseSafetyTests(unittest.TestCase):
    def test_archive_rerun_is_idempotent_and_rejects_changed_bytes(self):
        with (
            tempfile.TemporaryDirectory() as directory,
            patch.dict("os.environ", {"SOURCE_DATE_EPOCH": "315532800"}),
        ):
            root = Path(directory)
            stage, output = root / "stage", root / "out"
            stage.mkdir()
            (stage / "file.txt").write_text("original", encoding="utf-8")
            package.write_archive(stage, output, "example")
            archive = output / "example.zip"
            before = archive.read_bytes()
            package.write_archive(stage, output, "example")
            self.assertEqual(archive.read_bytes(), before)
            (stage / "file.txt").write_text("changed", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "refusing to replace"):
                package.write_archive(stage, output, "example")
            self.assertEqual(archive.read_bytes(), before)

    def test_existing_remote_assets_must_match_before_upload(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "example.zip"
            path.write_bytes(b"first")
            checksum = publisher.digest(path)
            matching = {"assets": [{"name": path.name, "digest": f"sha256:{checksum}"}]}
            self.assertEqual(
                publisher.verify_existing("owner/repo", "v1", matching, [path]), []
            )
            self.assertEqual(
                publisher.verify_existing("owner/repo", "v1", {"assets": []}, [path]),
                [path],
            )
            mismatched = {
                "assets": [{"name": path.name, "digest": "sha256:" + "0" * 64}]
            }
            with self.assertRaisesRegex(ValueError, "refusing to overwrite"):
                publisher.verify_existing("owner/repo", "v1", mismatched, [path])


if __name__ == "__main__":
    unittest.main()
