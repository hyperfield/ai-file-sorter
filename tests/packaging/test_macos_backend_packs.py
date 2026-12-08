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
import package_macos_backend_release as release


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
            runtime_source = built
            if backend == "metal":
                runtime_source = self.root / "built-metal"
                shutil.copytree(built, runtime_source, symlinks=True)
                shutil.copyfile(built / "libllama.dylib", runtime_source / "libggml-metal.dylib")
            packs.normalize(runtime_source, directory, architecture)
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

    def test_release_cli_matches_bundle_and_loose_build_without_modifying_manifests(self):
        bundle = self.root / "AI File Sorter Light.app"
        resources = bundle / "Contents/Resources"
        resources.mkdir(parents=True)
        bundled_manifest = resources / "BackendPacks.json"
        shutil.copyfile(self.manifest, bundled_manifest)
        before = self.manifest.read_bytes()
        output = self.root / "release packs"
        result = subprocess.run([sys.executable, str(SCRIPTS / "package_macos_backend_release.py"),
            "--light-bundle", str(bundle), "--light-directory", str(self.light),
            "--source", str(self.source), "--output-directory", str(output)],
            text=True, capture_output=True, check=True)
        directory = output / self.metadata["architecture"] / hashlib.sha256(before).hexdigest()
        self.assertIn(str(directory), result.stdout)
        for backend in ("cpu", "metal"):
            archive = directory / self.archive(backend).name
            self.assertEqual(packs.file_hash(archive), packs.file_hash(self.archive(backend)))
        self.assertEqual(self.manifest.read_bytes(), before)
        self.assertEqual(bundled_manifest.read_bytes(), before)
        self.assertEqual(release.manifest_path(bundle / "Contents/MacOS"), bundled_manifest)

    def test_release_mismatched_or_unsupported_manifests_leave_no_output(self):
        other = self.root / "other build"
        other.mkdir()
        (other / "BackendPacks.json").write_bytes(self.manifest.read_bytes() + b"\n")
        output = self.root / "rejected release"
        with self.assertRaisesRegex(ValueError, "different backend manifests"):
            release.package_release([self.light, other], self.source, output)
        self.assertFalse(output.exists())
        for value in ([], {**self.metadata, "schema_version": 2},
                {**self.metadata, "architecture": "windows-x64"},
                {**self.metadata, "runtimes": {"wcuda": []}}):
            with self.subTest(metadata=value):
                self.manifest.write_text(json.dumps(value))
                with self.assertRaises(ValueError):
                    release.package_release([self.light], self.source, output)
                self.assertFalse(output.exists())

    def test_release_cpu_only_and_existing_release_are_immutable(self):
        self.metadata["runtimes"].pop("wmetal")
        self.manifest.write_text(json.dumps(self.metadata))
        output = self.root / "CPU releases"
        directory = release.package_release([self.light], self.source, output)
        archive = directory / self.archive("cpu").name
        self.assertEqual({path.name for path in directory.iterdir()}, {archive.name})
        before = archive.read_bytes()
        with self.assertRaisesRegex(ValueError, "already exist"):
            release.package_release([self.light], self.source, output)
        self.assertEqual(archive.read_bytes(), before)

    def test_release_rejects_changed_unsigned_and_incomplete_sources(self):
        output = self.root / "invalid sources"
        licence = self.source / "cpu/bin/LICENSE-fixture.txt"
        original_licence = licence.read_bytes()
        licence.write_bytes(b"changed licence")
        with self.assertRaisesRegex(ValueError, "Runtime changed"):
            release.package_release([self.light], self.source, output)
        licence.write_bytes(original_licence)
        library = self.source / "cpu/bin/libllama.dylib"
        original_library = library.read_bytes()
        subprocess.run(["codesign", "--remove-signature", str(library)], check=True, capture_output=True)
        with self.assertRaises(subprocess.CalledProcessError):
            release.package_release([self.light], self.source, output)
        library.write_bytes(original_library)
        (self.source / "metal/bin/libggml-metal.dylib").unlink()
        with self.assertRaisesRegex(ValueError, "inventory differs"):
            release.package_release([self.light], self.source, output)
        self.assertFalse(output.exists())

    def test_release_rejects_unsafe_duplicate_and_missing_metal_metadata(self):
        original = self.manifest.read_bytes()
        runtime = self.metadata["runtimes"]["wocuda"]
        for name in ("../escape.dylib", "..", "folder\\escape.dylib", runtime[0]["name"]):
            with self.subTest(name=name):
                metadata = json.loads(original)
                metadata["runtimes"]["wocuda"].append({"name": name, "size": 1, "sha256": "0" * 64})
                self.manifest.write_text(json.dumps(metadata))
                with self.assertRaisesRegex(ValueError, "Unsafe or duplicate"):
                    release.package_release([self.light], self.source, self.root / "unsafe release")
        metadata = json.loads(original)
        metadata["runtimes"]["wmetal"] = [entry for entry in metadata["runtimes"]["wmetal"]
                                         if entry["name"] != "libggml-metal.dylib"]
        self.manifest.write_text(json.dumps(metadata))
        with self.assertRaisesRegex(ValueError, "Incomplete wmetal"):
            release.package_release([self.light], self.source, self.root / "unsafe release")
        self.assertFalse((self.root / "unsafe release").exists())

    def test_release_late_failures_leave_no_partial_release_or_staging(self):
        package = packs.package
        library = self.source / "metal/bin/libggml-metal.dylib"
        original_library = library.read_bytes()
        original_manifest = self.manifest.read_bytes()
        for change in ("runtime", "manifest"):
            with self.subTest(change=change):
                library.write_bytes(original_library)
                self.manifest.write_bytes(original_manifest)
                output = self.root / ("late-" + change)

                def change_during_packaging(*args, **kwargs):
                    if change == "runtime":
                        library.write_bytes(b"changed after preflight")
                    package(*args, **kwargs)
                    self.manifest.write_bytes(original_manifest + b"\n")

                with patch.object(release.packs, "package", side_effect=change_during_packaging):
                    with self.assertRaisesRegex(ValueError, "changed"):
                        release.package_release([self.light], self.source, output)
                self.assertEqual(list((output / self.metadata["architecture"]).iterdir()), [])


if __name__ == "__main__":
    unittest.main()
