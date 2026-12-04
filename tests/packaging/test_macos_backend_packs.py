"""Native signed Mach-O fixtures for macOS Light pack creation and offline installation."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

SCRIPTS = Path(__file__).resolve().parents[2] / "app/scripts"
sys.path.insert(0, str(SCRIPTS))
import macos_backend_packs as packs
import install_local_backends as installer


@unittest.skipUnless(sys.platform == "darwin", "native macOS signing and Mach-O tools")
class MacOSBackendPackTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="aifs-macos-packs-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.source = self.root / "source"
        self.light = self.root / "light"
        self.output = self.root / "packs"
        self.installation = self.root / "profile été Иван 東京"
        architecture = platform.machine()
        code = self.root / "fixture.c"
        code.write_text("int fixture(void) { return 42; }\n")
        built = self.root / "built"
        built.mkdir()
        subprocess.run(["clang", "-dynamiclib", str(code), "-o", str(built / "libllama.dylib"),
                        "-Wl,-headerpad_max_install_names"], check=True, capture_output=True)
        for name in packs.CORE:
            if name != "libllama.dylib":
                shutil.copyfile(built / "libllama.dylib", built / name)
        # All copies are distinct images after normalization, but aliases of the
        # same original image must collapse to one install ID and one final hash.
        (built / "libllama.0.dylib").symlink_to("libllama.dylib")
        for backend in ("cpu", "metal"):
            directory = self.source / backend / "bin"
            packs.normalize(built, directory, architecture)
            (directory / "LICENSE-fixture.txt").write_text("Fixture licence\n")
        self.metadata = packs.stage(self.source, self.light, architecture)
        self.manifest = self.light / "BackendPacks.json"
        packs.package(self.source, self.light, self.output, ("cpu", "metal"), self.root / "website")

    def archive(self, backend):
        return self.output / f"aifilesorter-backends-{self.metadata['architecture']}-{backend}.zip"

    def install(self, backend="cpu", archive=None):
        installer.install(archive or self.archive(backend), self.manifest, self.installation, backend)

    def test_signed_identity_alias_normalization_cpu_fallback_and_immutable_website_path(self):
        fingerprint = hashlib.sha256(self.manifest.read_bytes()).hexdigest()
        self.assertFalse((self.source / "cpu/bin/libllama.0.dylib").exists())
        with zipfile.ZipFile(self.archive("metal")) as archive:
            self.assertIn("wocuda/libllama.dylib", archive.namelist())
            self.assertIn("wmetal/libllama.dylib", archive.namelist())
            self.assertIn("wocuda/LICENSE-fixture.txt", archive.namelist())
        self.assertTrue((self.root / "website" / self.metadata["architecture"] / fingerprint / self.archive("metal").name).is_file())
        before = self.archive("metal").read_bytes()
        for path in self.source.rglob("*.dylib"):
            os.utime(path, (1700000000, 1700000000))
        packs.package(self.source, self.light, self.output, ("metal",), self.root / "website")
        self.assertEqual(self.archive("metal").read_bytes(), before)

    def test_unicode_non_default_install_reinstall_and_final_signatures(self):
        self.install("metal")
        self.install("metal")
        for runtime in ("wocuda", "wmetal"):
            for path in (self.installation / "lib/ggml" / runtime).glob("*.dylib"):
                subprocess.run(["codesign", "--verify", "--strict", str(path)], check=True, capture_output=True)
        self.assertFalse((self.light / "lib").exists())

    def test_cli_custom_artifact_root_keeps_staging_and_packaging_together(self):
        destination = self.root / "external artifacts"
        source = destination / "macos-backend-runtime" / platform.machine()
        shutil.copytree(self.source, source)
        light = self.root / "custom-light"
        with patch.dict(os.environ, {"AI_FILE_SORTER_DIST_DIR":str(destination)}):
            with patch.object(sys, "argv", ["macos_backend_packs.py", "--stage", "--light-directory", str(light)]):
                packs.main()
            with patch.object(sys, "argv", ["macos_backend_packs.py", "--light-directory", str(light), "--backends", "cpu"]):
                packs.main()
        expected = destination / "backend-packs" / self.archive("cpu").name
        self.assertTrue(expected.is_file())
        self.assertEqual((light / "BackendPacks.json").read_bytes(), self.manifest.read_bytes())

    def test_tampering_unsafe_incomplete_and_symlink_archives_preserve_existing_runtime(self):
        self.install()
        installed = self.installation / "lib/ggml/wocuda/libllama.dylib"
        before = installed.read_bytes()
        for name in ("wocuda/libllama.dylib", "../escape", "/escape"):
            bad = self.root / "bad.zip"
            with zipfile.ZipFile(bad, "w") as archive:
                archive.writestr(name, b"tampered")
            with self.assertRaises(ValueError):
                self.install(archive=bad)
            self.assertEqual(installed.read_bytes(), before)
        with zipfile.ZipFile(self.archive("cpu")) as source, zipfile.ZipFile(self.root / "link.zip", "w") as archive:
            for member in source.infolist():
                if member.filename == "wocuda/libllama.dylib":
                    member.create_system = 3
                    member.external_attr = 0o120777 << 16
                archive.writestr(member, source.read(member.filename))
        with self.assertRaises(ValueError):
            self.install(archive=self.root / "link.zip")
        self.assertEqual(installed.read_bytes(), before)

    def test_architecture_backend_family_signature_and_changed_source_rejections(self):
        with self.assertRaisesRegex(ValueError, "platform"):
            self.install("cuda")
        other = "macos-x64" if platform.machine() == "arm64" else "macos-arm64"
        self.metadata["architecture"] = other
        self.manifest.write_text(json.dumps(self.metadata))
        with self.assertRaisesRegex(ValueError, "architecture"):
            self.install()
        self.metadata["architecture"] = packs.ARCHITECTURES[platform.machine()]
        self.manifest.write_text(json.dumps(self.metadata))
        library = self.source / "cpu/bin/libllama.dylib"
        subprocess.run(["codesign", "--remove-signature", str(library)], check=True, capture_output=True)
        with self.assertRaises(subprocess.CalledProcessError):
            packs.stage(self.source, self.root / "unsigned", platform.machine())
        with self.assertRaises(ValueError):
            packs.package(self.source, self.light, self.output, ("cpu",))

    def test_active_runtime_lock_and_redirect_outside_storage_are_rejected(self):
        import fcntl
        self.installation.mkdir()
        with (self.installation / "backend-install.lock").open("wb") as lock:
            fcntl.flock(lock, fcntl.LOCK_SH)
            with self.assertRaisesRegex(ValueError, "Close AI File Sorter"):
                self.install()
        external = self.root / "outside"
        external.mkdir()
        shutil.rmtree(self.installation / "lib")
        (self.installation / "lib").symlink_to(external, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, "outside"):
            self.install()
        self.assertFalse((external / "ggml/wocuda").exists())


if __name__ == "__main__":
    unittest.main()
