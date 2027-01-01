"""Exercise deployment preparation and publication with local build artifacts."""
from contextlib import redirect_stderr, redirect_stdout
import io
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import download_list


class Deployment(unittest.TestCase):
    def setUp(self):
        temporary = TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.staged = Path(temporary.name) / "to_deploy"
        self.staged.mkdir()
        build = patch.dict(os.environ, {
            "FS_VIEWER_VERSION": "7.1.0",
            "FS_VIEWER_BUILD": "12345",
            "FS_VIEWER_RELEASE_TYPE": "Nightly",
        }, clear=True)
        build.start()
        self.addCleanup(build.stop)

    def run_phase(self, phase):
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()) as errors:
            return download_list.main([str(self.staged), phase]), errors.getvalue()

    def test_prepare_organizes_builds_then_publish_uses_manifest(self):
        mac = self.staged / "Nightly-macos-15-regular-sl-artifacts.zip"
        mac.mkdir()
        dmg = "Phoenix-Firestorm-Nightly_LEGACY-7-1-0-12345.dmg"
        (mac / dmg).write_bytes(b"installer")
        (mac / "build").mkdir()
        (mac / "build/Phoenix_Nightly_7-1-0-12345_hvk_symbols-darwin-64.tar.bz2").write_bytes(b"symbols")

        linux = self.staged / "Nightly-ubuntu-24.04-avx-os-artifacts.zip"
        archive = "Phoenix-FirestormOS-Nightlyx64_AVX2-7-1-0-12345.tar.xz"
        with ZipFile(linux, "w") as artifacts:
            artifacts.writestr("build/newview/" + archive, b"archive")

        with patch.object(download_list, "update_fs_version_mgr") as update, \
                patch.object(download_list, "post_discord") as discord:
            result, errors = self.run_phase("--prepare")
            self.assertEqual(result, 0, errors)
            update.assert_not_called()
            discord.assert_not_called()
            manifest_path = self.staged / "deployment-manifest.json"
            manifest = json.loads(manifest_path.read_text())
            self.assertEqual(set(manifest["downloadable_artifacts"]), {"SL-regular-mac", "OS-avx-linux"})
            hosted = self.staged / "nightly"
            self.assertTrue((hosted / "mac" / dmg).is_file())
            self.assertTrue((hosted / "linux" / archive).is_file())
            self.assertEqual(len(list((hosted / "symbols").iterdir())), 1)
            self.assertFalse((hosted / manifest_path.name).exists())

            with patch.dict(os.environ, FS_BUILD_WEBHOOK_URL="dummy-hook", FS_VERSION_MGR_KEY="dummy-key"), \
                    patch.object(download_list, "unpack_artifacts") as unpack, \
                    patch.object(download_list, "get_md5") as checksum:
                result, errors = self.run_phase("--publish")
            self.assertEqual(result, 0, errors)
            unpack.assert_not_called()
            checksum.assert_not_called()
            update.assert_called_once_with(
                {"build_type": "Nightly", "downloadable_artifacts": manifest["downloadable_artifacts"]},
                manifest["build"], "dummy-key")
            discord.assert_called_once()
            hook, message = discord.call_args.args
            self.assertEqual(hook, "dummy-hook")
            self.assertIn("/nightly/mac/" + dmg, message)
            self.assertIn("/nightly/linux/" + archive, message)
            self.assertNotIn("MS Windows", message)
            self.assertNotIn("NOT AVAILABLE", message)

    def test_empty_or_invalid_staging_cannot_produce_a_manifest(self):
        result, errors = self.run_phase("--prepare")
        self.assertEqual(result, 1)
        self.assertIn("No staged viewer artifacts", errors)
        malformed = self.staged / "Nightly-macos-15-regular-sl-artifacts.zip"
        malformed.mkdir()
        (malformed / "symbols.bz2").write_bytes(b"symbols")
        result, errors = self.run_phase("--prepare")
        self.assertEqual(result, 1)
        self.assertIn("Expected one installer or archive", errors)
        self.assertFalse((self.staged / "deployment-manifest.json").exists())

    def test_changed_build_cannot_publish_prepared_links(self):
        artifact = self.staged / "Nightly-windows-2022-regular-sl-artifacts.zip"
        artifact.mkdir()
        (artifact / "Phoenix-Firestorm-Nightly_LEGACY-7-1-0-12345_Setup.exe").write_bytes(b"installer")
        result, errors = self.run_phase("--prepare")
        self.assertEqual(result, 0, errors)
        with patch.dict(os.environ, FS_VIEWER_BUILD="12346", FS_BUILD_WEBHOOK_URL="dummy-hook",
                        FS_VERSION_MGR_KEY="dummy-key"), \
                patch.object(download_list, "update_fs_version_mgr") as update, \
                patch.object(download_list, "post_discord") as discord:
            result, errors = self.run_phase("--publish")
        self.assertEqual(result, 1)
        self.assertIn("does not match the requested build", errors)
        update.assert_not_called()
        discord.assert_not_called()
