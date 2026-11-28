"""Verify Linux Light pack identity, CPU fallback, integrity and transactional setup."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

SCRIPTS = Path(__file__).resolve().parents[2] / "app/scripts"


def module(name):
    spec = importlib.util.spec_from_file_location(name, SCRIPTS / f"{name}.py")
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


packs = module("linux_backend_packs")
installer = module("install_local_backends")
bundler = module("bundle_linux_backend_dependencies")


@unittest.skipUnless(sys.platform == "linux", "Linux backend packs")
class LinuxBackendPackTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.source, self.light, self.output = (self.root / name for name in ("source", "light", "output"))
        self.installation = self.root / "user storage été Иван 東京"
        for backend in ("cpu", "cuda", "vulkan"):
            directory = self.source / backend / "bin"
            directory.mkdir(parents=True)
            for name in packs.CORE:
                (directory / name).write_bytes(f"{backend}:{name}".encode())
        (self.source / "cpu/bin/libgomp.so.1").write_bytes(b"OpenMP runtime fixture")
        (self.source / "cpu/bin/LICENSE-libgomp.so.1.txt").write_text("Runtime license fixture")
        packs.stage(self.source, self.light)
        packs.package(self.source, self.light, self.output, ("cpu", "cuda", "vulkan"), self.root / "website")
        self.manifest = self.light / "BackendPacks.json"
        self.metadata = json.loads(self.manifest.read_text())

    def archive(self, backend):
        return self.output / f"aifilesorter-backends-{self.metadata['architecture']}-{backend}.zip"

    def install(self, backend="cpu", archive=None):
        installer.install(archive or self.archive(backend), self.manifest, self.installation, backend)

    def test_gpu_packs_include_separate_cpu_and_exact_website_identity(self):
        identity = hashlib.sha256(self.manifest.read_bytes()).hexdigest()
        for backend in ("cuda", "vulkan"):
            with zipfile.ZipFile(self.archive(backend)) as archive:
                self.assertIn("wocuda/libllama.so.0", archive.namelist())
                self.assertIn("wocuda/libgomp.so.1", archive.namelist())
                self.assertIn("wocuda/LICENSE-libgomp.so.1.txt", archive.namelist())
                self.assertIn(f"{packs.RUNTIMES[backend]}/libllama.so.0", archive.namelist())
            self.assertTrue((self.root / "website" / self.metadata["architecture"] / identity / self.archive(backend).name).exists())

    def test_install_and_reinstall_into_separate_unicode_user_directory(self):
        self.install("cuda")
        self.install("cuda")
        self.assertEqual((self.installation / "lib/ggml/wocuda/libllama.so.0").read_bytes(), b"cpu:libllama.so.0")
        self.assertFalse((self.light / "lib").exists())
        self.assertEqual((self.installation / "lib/ggml/wocuda/LICENSE-libgomp.so.1.txt").stat().st_mode & 0o777, 0o644)
        self.assertFalse(list((self.installation / "lib/ggml").glob(".install-*")))

    def test_corruption_missing_and_unsafe_entries_preserve_installed_runtime(self):
        self.install()
        for entries in ({"wocuda/libllama.so.0": b"corrupted"}, {"../unsafe": b"x"}, {}):
            archive = self.root / "bad.zip"
            with zipfile.ZipFile(archive, "w") as writer:
                for name, content in entries.items():
                    writer.writestr(name, content)
            with self.assertRaises(ValueError):
                self.install(archive=archive)
            self.assertEqual((self.installation / "lib/ggml/wocuda/libllama.so.0").read_bytes(), b"cpu:libllama.so.0")

    def test_active_runtime_lock_prevents_installation(self):
        import fcntl
        self.installation.mkdir()
        with (self.installation / "backend-install.lock").open("wb") as lock:
            fcntl.flock(lock, fcntl.LOCK_SH)
            with self.assertRaisesRegex(ValueError, "Close AI File Sorter"):
                self.install()

    def test_repackaging_is_immutable_when_only_source_timestamps_change(self):
        before = self.archive("cpu").read_bytes()
        for path in (self.source / "cpu/bin").iterdir():
            os.utime(path, (1700000000, 1700000000))
        packs.package(self.source, self.light, self.output, ("cpu",), self.root / "website")
        self.assertEqual(self.archive("cpu").read_bytes(), before)

    def test_dependency_bundle_includes_runtime_not_gpu_drivers_and_handles_spaces(self):
        system = self.root / "system libraries"
        system.mkdir()
        dependency = system / "libgomp.so.1"
        dependency.write_bytes(b"system OpenMP library")
        notice = system / "COPYING"
        notice.write_text("dependency license")
        response = subprocess.CompletedProcess([], 0, stdout=f" libgomp.so.1 => {dependency} (0x1234)\n libcuda.so.1 => /usr/lib/libcuda.so.1 (0x1234)\n")
        with patch.object(bundler.subprocess, "run", return_value=response), patch.object(bundler, "license_files", return_value=[notice]):
            bundler.bundle(self.source / "cpu/bin")
        self.assertEqual((self.source / "cpu/bin/libgomp.so.1").read_bytes(), dependency.read_bytes())
        self.assertTrue((self.source / "cpu/bin/LICENSE-libgomp.so.1-0.txt").is_file())
        self.assertFalse((self.source / "cpu/bin/libcuda.so.1").exists())
        response.stdout = " libgomp.so.1 => not found\n"
        with patch.object(bundler.subprocess, "run", return_value=response), self.assertRaisesRegex(RuntimeError, "missing backend dependency"):
            bundler.dependencies(self.source / "cpu/bin")

    def test_changed_artifacts_and_wrong_architecture_are_rejected(self):
        (self.source / "cpu/bin/libllama.so.0").write_bytes(b"changed")
        with self.assertRaises(ValueError):
            packs.package(self.source, self.light, self.output, ("cpu",))
        self.metadata["architecture"] = "invalid"
        self.manifest.write_text(json.dumps(self.metadata))
        with self.assertRaisesRegex(ValueError, "architecture"):
            self.install()


if __name__ == "__main__":
    unittest.main()
