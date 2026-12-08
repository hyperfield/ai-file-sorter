"""Check signed Light bundles after read-only relocation and optional runtime maintenance."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import unittest
import uuid

import test_headless_stdout as headless
from test_windows_light import WindowsLightTests as SharedLightChecks


@unittest.skipUnless(sys.platform == "darwin", "native signed macOS Light bundle")
class MacOSLightBundleTests(headless.HeadlessOutputTests):
    bundle = None
    cpu_pack = None
    metal_pack = None
    write_config = SharedLightChecks.write_config
    start_api = SharedLightChecks.start_api
    test_text_api_analysis_creates_a_review_plan = SharedLightChecks.test_text_api_analysis_creates_a_review_plan
    test_image_api_analysis_uploads_an_image_and_suggests_a_name = SharedLightChecks.test_image_api_analysis_uploads_an_image_and_suggests_a_name

    def launch_empty(self, executable, backend=None):
        environment = dict(self.environment)
        if backend:
            environment["AI_FILE_SORTER_GPU_BACKEND"] = backend
        result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
            "--review-only", "--status-file", str(self.status), app_path=executable, environment=environment)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, "completed")
        return result

    def prepare_change(self, bundle, root, backend, archive):
        resources = bundle / "Contents/Resources"
        stage_id = uuid.uuid4().hex
        stage = root / ".backend-maintenance/staging" / stage_id
        result = subprocess.run([sys.executable, str(resources / "install_local_backends.py"),
            "--backend", backend, "--source", str(archive), "--manifest", str(resources / "BackendPacks.json"),
            "--install-directory", str(stage)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        ids = ["cpu"] if backend == "cpu" else ["cpu", backend]
        self.queue(root, resources / "BackendPacks.json", {key: stage_id for key in ids})

    @staticmethod
    def queue(root, manifest, changes):
        pending = root / ".backend-maintenance/pending.json"
        pending.parent.mkdir(parents=True, exist_ok=True)
        pending.write_text(json.dumps({"schema_version":1,
            "build_id":hashlib.sha256(manifest.read_bytes()).hexdigest(), "changes":changes}), encoding="utf-8")

    def test_signed_read_only_relocated_bundle_installs_reinstalls_and_removes_backends(self):
        if self.cpu_pack is None:
            self.skipTest("Pass --cpu-pack for the signed-bundle maintenance lifecycle.")
        moved = self.root / "relocated été 東京" / self.bundle.name
        shutil.copytree(self.bundle, moved, symlinks=True)
        modes = {}
        for path in [moved, *moved.rglob("*")]:
            if path.is_symlink():
                continue
            modes[path] = path.stat().st_mode
            path.chmod(modes[path] & ~0o222)
        self.addCleanup(lambda: [path.chmod(mode) for path, mode in modes.items() if path.exists()])
        executable = moved / "Contents/MacOS" / self.app_path.name
        manifest = moved / "Contents/Resources/BackendPacks.json"
        fingerprint = hashlib.sha256(manifest.read_bytes()).hexdigest()
        root = (Path(self.environment["AI_FILE_SORTER_CONFIG_DIR"]) / "backends" / fingerprint).resolve()
        initial = self.launch_empty(executable)
        self.assertNotIn("Loaded macOS local runtime", initial.stderr)
        for backend, archive in (("cpu", self.cpu_pack), ("metal", self.metal_pack), ("cpu", self.cpu_pack)):
            if archive is None:
                continue
            self.prepare_change(moved, root, backend, archive)
            loaded = self.launch_empty(executable, "cpu" if backend == "cpu" else None)
            self.assertIn("Loaded macOS local runtime", loaded.stderr)
            if backend == "cpu":
                self.assertIn(f"{root}/lib/ggml/wocuda", loaded.stderr)
            self.assertFalse((root / ".backend-maintenance/pending.json").exists())
        model = root / "models/keep.gguf"
        model.parent.mkdir()
        model.write_bytes(b"keep model storage")
        config = self.root / "config/AIFileSorter/config.ini"
        before = config.read_bytes()
        self.queue(root, manifest, {"cpu":None, "metal":None})
        removed = self.launch_empty(executable)
        self.assertNotIn("Loaded macOS local runtime", removed.stderr)
        self.assertFalse((root / "lib/ggml/wocuda").exists())
        self.assertFalse((root / "lib/ggml/wmetal").exists())
        self.assertEqual(model.read_bytes(), b"keep model storage")
        self.assertEqual(config.read_bytes(), before)
        self.app_path = executable
        self.test_text_api_analysis_creates_a_review_plan()
        self.test_image_api_analysis_uploads_an_image_and_suggests_a_name()
        subprocess.run(["codesign", "--verify", "--deep", "--strict", str(moved)], check=True, capture_output=True)
        scripts = Path(__file__).resolve().parents[2] / "app/scripts"
        subprocess.run([sys.executable, str(scripts / "macos_bundle_runtime.py"), "audit-light",
                        "--bundle", str(moved), "--executable", str(executable)], check=True, capture_output=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bundle", required=True, type=Path)
    parser.add_argument("--cpu-pack", type=Path)
    parser.add_argument("--metal-pack", type=Path)
    arguments, test_arguments = parser.parse_known_args()
    MacOSLightBundleTests.bundle = arguments.bundle.resolve()
    with (MacOSLightBundleTests.bundle / "Contents/Info.plist").open("rb") as stream:
        executable = plistlib.load(stream)["CFBundleExecutable"]
    MacOSLightBundleTests.app_path = MacOSLightBundleTests.bundle / "Contents/MacOS" / executable
    MacOSLightBundleTests.cpu_pack = arguments.cpu_pack.resolve() if arguments.cpu_pack else None
    MacOSLightBundleTests.metal_pack = arguments.metal_pack.resolve() if arguments.metal_pack else None
    del SharedLightChecks
    unittest.main(argv=[sys.argv[0], *test_arguments])
