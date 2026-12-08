"""Exercise the real Linux Light app, API analysis and optional runtime loading."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import unittest

import test_headless_stdout as headless
from test_windows_light import WindowsLightTests as SharedLightChecks


@unittest.skipUnless(sys.platform == "linux", "Linux Light build")
class LinuxLightTests(headless.HeadlessOutputTests):
    cpu_pack = None
    directory = None
    per_user_backends = True
    backend_directory = SharedLightChecks.backend_directory
    write_config = SharedLightChecks.write_config
    start_api = SharedLightChecks.start_api
    test_text_api_analysis_creates_a_review_plan = SharedLightChecks.test_text_api_analysis_creates_a_review_plan
    test_image_api_analysis_uploads_an_image_and_suggests_a_name = SharedLightChecks.test_image_api_analysis_uploads_an_image_and_suggests_a_name
    test_missing_local_runtime_fails_with_setup_guidance = SharedLightChecks.test_missing_local_runtime_fails_with_setup_guidance
    test_restart_handoff_waits_for_previous_process_before_startup = SharedLightChecks.test_restart_handoff_waits_for_previous_process_before_startup
    test_queued_backend_install_and_removal_apply_before_runtime_loading = SharedLightChecks.test_queued_backend_install_and_removal_apply_before_runtime_loading

    def setUp(self):
        super().setUp()
        for key in tuple(self.environment):
            if key.startswith(("AI_FILE_SORTER_GGML", "AI_FILE_SORTER_GPU", "LLAMA_", "GGML_")):
                self.environment.pop(key)

    def test_executable_has_no_direct_llama_or_ggml_dependencies(self):
        result = subprocess.run(["ldd", str(self.app_path)], capture_output=True, text=True, check=True)
        for name in ("libllama", "libggml", "libmtmd", "libaifs-chat"):
            self.assertNotIn(name, result.stdout)
        for name in ("BackendPacks.json", "install_local_backends.py"):
            self.assertTrue((self.directory / name).is_file())

    def test_installed_cpu_pack_loads_from_user_storage_after_restart(self):
        if self.cpu_pack is None:
            self.skipTest("Pass --cpu-pack to exercise real runtime installation.")
        stage = self.root / "installed-app"
        stage.mkdir()
        for name in (self.app_path.name, "BackendPacks.json", "install_local_backends.py"):
            shutil.copy2(self.directory / name, stage / name)
        fingerprint = hashlib.sha256((stage / "BackendPacks.json").read_bytes()).hexdigest()
        destination = Path(self.environment["AI_FILE_SORTER_CONFIG_DIR"]) / "backends" / fingerprint
        setup = subprocess.run([sys.executable, str(stage / "install_local_backends.py"),
                                "--backend", "cpu", "--source", str(self.cpu_pack),
                                "--manifest", str(stage / "BackendPacks.json"),
                                "--install-directory", str(destination)], capture_output=True, text=True)
        self.assertEqual(setup.returncode, 0, setup.stdout + setup.stderr)
        result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
                             "--review-only", "--status-file", str(self.status), app_path=stage / self.app_path.name)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, "completed")
        self.assertIn(f"Loaded Linux local runtime from '{destination}/lib/ggml/wocuda'", result.stderr)
        self.assertFalse((stage / "lib").exists())

    def test_leftover_gpu_pack_is_skipped_when_its_driver_is_unavailable(self):
        if self.cpu_pack is None:
            self.skipTest("Pass --cpu-pack to exercise hardware-aware runtime selection.")
        application = self.root / "moved-app"
        application.mkdir()
        for name in (self.app_path.name, "BackendPacks.json", "install_local_backends.py"):
            shutil.copy2(self.directory / name, application / name)
        manifest_path = application / "BackendPacks.json"
        manifest = json.loads(manifest_path.read_text())
        # A valid CPU runtime in the GPU slot makes an incorrect selection observable
        # without requiring a real GPU or loading an incompatible shared library.
        manifest["runtimes"]["wvulkan"] = manifest["runtimes"]["wocuda"]
        manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
        fingerprint = hashlib.sha256(manifest_path.read_bytes()).hexdigest()
        destination = Path(self.environment["AI_FILE_SORTER_CONFIG_DIR"]) / "backends" / fingerprint
        setup = subprocess.run([sys.executable, str(application / "install_local_backends.py"), "--backend", "cpu",
                                "--source", str(self.cpu_pack), "--manifest", str(manifest_path),
                                "--install-directory", str(destination)], capture_output=True, text=True)
        self.assertEqual(setup.returncode, 0, setup.stdout + setup.stderr)
        shutil.copytree(destination / "lib/ggml/wocuda", destination / "lib/ggml/wvulkan")
        no_driver = str(self.root / "unavailable-vulkan-driver.json")
        environment = {**self.environment, "AI_FILE_SORTER_GPU_BACKEND": "vulkan",
                       "VK_DRIVER_FILES": no_driver, "VK_ICD_FILENAMES": no_driver}
        result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
                             "--review-only", "--status-file", str(self.status),
                             environment=environment, app_path=application / self.app_path.name)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, "completed")
        self.assertIn(f"Loaded Linux local runtime from '{destination}/lib/ggml/wocuda'", result.stderr)
        self.assertNotIn(f"Loaded Linux local runtime from '{destination}/lib/ggml/wvulkan'", result.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", required=True, type=Path)
    parser.add_argument("--cpu-pack", type=Path)
    arguments, test_arguments = parser.parse_known_args()
    LinuxLightTests.app_path = arguments.app.resolve()
    LinuxLightTests.directory = LinuxLightTests.app_path.parent
    LinuxLightTests.cpu_pack = arguments.cpu_pack.resolve() if arguments.cpu_pack else None
    del SharedLightChecks
    unittest.main(argv=[sys.argv[0], *test_arguments])
