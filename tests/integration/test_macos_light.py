"""Exercise native macOS Light startup, API-only analysis, relocation and optional dylibs."""
import argparse
import fcntl
import json
from pathlib import Path
import shutil
import subprocess
import sys
import unittest

import test_headless_stdout as headless
from test_windows_light import WindowsLightTests as SharedLightChecks


@unittest.skipUnless(sys.platform == "darwin", "native macOS Light build")
class MacOSLightTests(headless.HeadlessOutputTests):
    directory = None
    cpu_pack = None
    metal_pack = None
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

    def relocate(self):
        application = self.root / "relocated application été 東京"
        application.mkdir()
        for name in (self.app_path.name, "BackendPacks.json", "install_local_backends.py", "libpdfium.dylib"):
            if (self.directory / name).is_file():
                shutil.copy2(self.directory / name, application / name)
        return application

    def install(self, application, backend):
        archive = self.metal_pack if backend == "metal" else self.cpu_pack
        if archive is None:
            self.skipTest(f"Pass --{backend}-pack for real runtime installation.")
        destination = self.backend_directory(application)
        result = subprocess.run([sys.executable, str(application / "install_local_backends.py"),
            "--backend", backend, "--source", str(archive), "--manifest", str(application / "BackendPacks.json"),
            "--install-directory", str(destination)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return destination.resolve()

    def test_executable_has_no_inference_dependencies_and_starts_api_only(self):
        result = subprocess.run(["otool", "-L", str(self.app_path)], check=True, capture_output=True, text=True)
        for name in ("libllama", "libggml", "libmtmd", "libaifs-chat"):
            self.assertNotIn(name, result.stdout)
            self.assertFalse(list(self.directory.glob(name + "*.dylib")))
        self.assertTrue((self.directory / "BackendPacks.json").is_file())
        result = self.launch("--self-test=tls")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("Loaded macOS local runtime", result.stderr)

    def test_installed_cpu_pack_loads_after_read_only_application_relocation(self):
        application = self.relocate()
        destination = self.install(application, "cpu")
        application.chmod(0o555)
        self.addCleanup(application.chmod, 0o755)
        result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
            "--review-only", "--status-file", str(self.status), app_path=application / self.app_path.name)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, "completed")
        self.assertIn(f"Loaded macOS local runtime from '{destination}/lib/ggml/wocuda'", result.stderr)
        self.assertFalse((application / "lib").exists())

    def test_missing_manifest_fails_before_writing_to_the_application(self):
        application = self.relocate()
        (application / "BackendPacks.json").unlink()
        application.chmod(0o555)
        self.addCleanup(application.chmod, 0o755)
        result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
                             "--review-only", app_path=application / self.app_path.name)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("BackendPacks.json", result.stderr)
        self.assertFalse((application / "backend-install.lock").exists())

    def test_metal_pack_selection_and_explicit_cpu_fallback(self):
        application = self.relocate()
        destination = self.install(application, "metal")
        result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
            "--review-only", "--status-file", str(self.status), app_path=application / self.app_path.name)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, "completed")
        self.assertIn("Loaded macOS local runtime", result.stderr)
        # Native Intel and headless hosts without a usable Metal device retain CPU.
        self.assertTrue(any(f"{destination}/lib/ggml/{runtime}" in result.stderr for runtime in ("wmetal", "wocuda")))
        cpu = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
            "--review-only", "--status-file", str(self.status), app_path=application / self.app_path.name,
            environment={**self.environment, "AI_FILE_SORTER_GPU_BACKEND": "cpu"})
        self.assertEqual(cpu.returncode, 0, cpu.stdout + cpu.stderr)
        self.assertIn(f"{destination}/lib/ggml/wocuda", cpu.stderr)
        # Corruption of any signed Metal payload is rejected, leaving CPU usable.
        damaged = destination / "lib/ggml/wmetal/libggml-metal.dylib"
        if damaged.is_file():
            with damaged.open("ab") as stream:
                stream.write(b"tampered")
            fallback = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
                "--review-only", "--status-file", str(self.status), app_path=application / self.app_path.name)
            self.assertEqual(fallback.returncode, 0, fallback.stdout + fallback.stderr)
            self.assertIn(f"{destination}/lib/ggml/wocuda", fallback.stderr)
            self.assertNotIn(f"{destination}/lib/ggml/wmetal'", fallback.stderr)

    def test_active_backend_installation_blocks_startup(self):
        destination = self.backend_directory(self.directory)
        destination.mkdir(parents=True)
        with (destination / "backend-install.lock").open("wb") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source), "--review-only")
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn("setup is in progress", result.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", required=True, type=Path)
    parser.add_argument("--cpu-pack", type=Path)
    parser.add_argument("--metal-pack", type=Path)
    arguments, test_arguments = parser.parse_known_args()
    MacOSLightTests.app_path = arguments.app.resolve()
    MacOSLightTests.directory = MacOSLightTests.app_path.parent
    MacOSLightTests.cpu_pack = arguments.cpu_pack.resolve() if arguments.cpu_pack else None
    MacOSLightTests.metal_pack = arguments.metal_pack.resolve() if arguments.metal_pack else None
    del SharedLightChecks
    unittest.main(argv=[sys.argv[0], *test_arguments])
