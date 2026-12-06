"""Exercise real Light startup and API analysis with no local inference runtime."""

import argparse
import base64
import ctypes
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import unittest
import uuid

import test_headless_stdout as headless


@unittest.skipUnless(sys.platform == "win32", "Windows Light build")
class WindowsLightTests(headless.HeadlessOutputTests):
    directory = None
    cpu_pack = None
    per_user_backends = False

    def backend_directory(self, application_directory):
        if not self.per_user_backends:
            return application_directory
        fingerprint = hashlib.sha256((application_directory / 'BackendPacks.json').read_bytes()).hexdigest()
        return Path(self.environment['AI_FILE_SORTER_CONFIG_DIR']) / 'backends' / fingerprint

    def setUp(self):
        super().setUp()
        for key in tuple(self.environment):
            if key.startswith(("AI_FILE_SORTER_GGML", "AI_FILE_SORTER_GPU", "LLAMA_", "GGML_")):
                self.environment.pop(key)

    def write_config(self, text):
        path = self.root / "config/AIFileSorter/config.ini"
        path.write_text(text, encoding="utf-8")

    def start_api(self, reply):
        requests = []

        class Handler(BaseHTTPRequestHandler):
            def do_POST(self):
                request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                requests.append(request)
                answer = reply(request)
                body = json.dumps({"choices": [{"message": {"role": "assistant", "content": answer}}]}).encode()
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *_args):
                pass

        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        self.addCleanup(server.server_close)
        self.addCleanup(worker.join)
        self.addCleanup(server.shutdown)
        self.write_config(
            "[Settings]\nLanguage=English\nLLMChoice=Remote_Custom\n"
            "SortingMode=GeneratedCategories\nUseSubcategories=false\n"
            "VisualModelId=http-vision:fixture\nAnalyzeImagesByContent=true\n"
            "AnalyzeDocumentsByContent=false\nAddImageDatePlaceToFilename=false\n"
            "[CustomApis]\nActiveCustomApiId=fixture\nCustomApiIds=fixture\n"
            "[CustomApi_fixture]\nName=Fixture\nModel=fixture\nImageAnalysisEnabled=true\n"
            f"BaseUrl=http://127.0.0.1:{server.server_port}/v1\n"
        )
        return requests

    def test_release_contains_setup_and_excludes_inference_payloads(self):
        for name in ("BackendPacks.json", "Install-LocalBackends.ps1", "backend-install.lock"):
            self.assertTrue((self.directory / name).is_file(), name)
        for pattern in ("llama*.dll", "ggml*.dll", "mtmd.dll", "cublas*.dll", "cudart*.dll", "vulkan-1.dll", "libopenblas*.dll"):
            self.assertFalse(list(self.directory.rglob(pattern)), pattern)

    def test_launcher_and_direct_app_start_without_local_backends(self):
        for name in ("aifilesorter.exe", "aifilesorter-bin.exe"):
            with self.subTest(name=name):
                result = self.launch("--self-test=tls", app_path=self.directory / name)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_restart_handoff_waits_for_previous_process_before_startup(self):
        previous = subprocess.Popen(
            [sys.executable, "-c", "import sys; print('ready', flush=True); sys.stdin.buffer.read()"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        )
        replacement = None
        try:
            self.assertEqual(previous.stdout.readline().strip(), b"ready")
            replacement = subprocess.Popen(
                [str(self.app_path), "--self-test=tls"], cwd=self.root,
                env={**self.environment, "AI_FILE_SORTER_RESTART_PARENT_PID": str(previous.pid)},
                stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            )
            with self.assertRaises(subprocess.TimeoutExpired):
                replacement.wait(timeout=1)
            previous.communicate(timeout=headless.PROCESS_TIMEOUT_SECONDS)
            stdout, stderr = replacement.communicate(timeout=headless.PROCESS_TIMEOUT_SECONDS)
            self.assertEqual(replacement.returncode, 0, (stdout + stderr).decode("utf-8"))
        finally:
            for process in (replacement, previous):
                if process is not None:
                    if process.poll() is None:
                        process.kill()
                    process.communicate(timeout=headless.PROCESS_TIMEOUT_SECONDS)

    def test_active_backend_installation_blocks_startup(self):
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.CreateFileW.argtypes = (wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                      wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE)
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
        generic_read_write = 0xC0000000
        open_existing = 3
        lock_directory = self.backend_directory(self.directory)
        lock_directory.mkdir(parents=True, exist_ok=True)
        (lock_directory / 'backend-install.lock').touch(exist_ok=True)
        lock = kernel.CreateFileW(str(lock_directory / 'backend-install.lock'), generic_read_write,
                                  0, None, open_existing, 0, None)
        self.assertNotEqual(lock, wintypes.HANDLE(-1).value)
        try:
            result = self.launch('--headless', '--operation', 'categorize', '--path', str(self.source), '--review-only')
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn('backend installation is in progress', result.stderr)
        finally:
            kernel.CloseHandle(lock)

    def test_queued_backend_install_and_removal_apply_before_runtime_loading(self):
        if self.cpu_pack is None:
            self.skipTest("Pass --cpu-pack to exercise restart-time backend changes.")
        application = self.root / "managed-app"
        if sys.platform == "win32":
            shutil.copytree(self.directory, application)
        else:
            application.mkdir()
            for name in (self.app_path.name, "BackendPacks.json", "install_local_backends.py"):
                shutil.copy2(self.directory / name, application / name)
            if sys.platform == "darwin" and (self.directory / "libpdfium.dylib").is_file():
                shutil.copy2(self.directory / "libpdfium.dylib", application / "libpdfium.dylib")
        destination = self.backend_directory(application)
        maintenance = destination / ".backend-maintenance"
        stage_id = uuid.uuid4().hex
        stage = maintenance / "staging" / stage_id
        manifest = application / "BackendPacks.json"
        if sys.platform == "win32":
            command = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                       str(application / "Install-LocalBackends.ps1"), "-Backend", "Cpu",
                       "-Source", str(self.cpu_pack), "-InstallDirectory", str(stage), "-ManifestPath", str(manifest)]
        else:
            command = [sys.executable, str(application / "install_local_backends.py"), "--backend", "cpu",
                       "--source", str(self.cpu_pack), "--install-directory", str(stage), "--manifest", str(manifest)]
        prepared = subprocess.run(command, capture_output=True, timeout=headless.PROCESS_TIMEOUT_SECONDS)
        self.assertEqual(prepared.returncode, 0, prepared.stdout + prepared.stderr)
        fingerprint = hashlib.sha256(manifest.read_bytes()).hexdigest()
        pending = maintenance / "pending.json"
        pending.write_text(json.dumps({"schema_version": 1, "build_id": fingerprint, "changes": {"cpu": stage_id}}), encoding="utf-8")
        model = destination / "models/keep.gguf"
        model.parent.mkdir(parents=True)
        model.write_bytes(b"model-must-survive")
        runtime = destination / "lib/ggml/wocuda"
        self.assertFalse(runtime.exists())
        executable = application / self.app_path.name
        result = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
                             "--review-only", "--status-file", str(self.status), app_path=executable)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, "completed")
        self.assertTrue(runtime.is_dir())
        self.assertFalse(pending.exists())
        self.assertFalse(stage.exists())
        runtime_message = {"win32": "Loaded Windows ggml runtime", "darwin": "Loaded macOS local runtime"}.get(sys.platform, "Loaded Linux local runtime")
        self.assertIn(runtime_message, result.stderr)
        pending.write_text(json.dumps({"schema_version": 1, "build_id": fingerprint,
                                      "changes": {name: None for name in ("cpu", "cuda", "vulkan")}}), encoding="utf-8")
        if sys.platform == "win32":
            executable = application / "aifilesorter.exe"
        removed = self.launch("--headless", "--operation", "categorize", "--path", str(self.source),
                              "--review-only", "--status-file", str(self.status), app_path=executable)
        self.assertEqual(removed.returncode, 0, removed.stdout + removed.stderr)
        self.assert_status_stream(removed, "completed")
        self.assertFalse(runtime.exists())
        self.assertFalse(pending.exists())
        self.assertEqual(model.read_bytes(), b"model-must-survive")
        self.assertNotIn(runtime_message, removed.stderr)

    def test_text_api_analysis_creates_a_review_plan(self):
        requests = self.start_api(lambda _: 'Documents')
        source = self.source / "invoice.txt"
        source.write_text("Fixture", encoding="utf-8")
        plan = self.root / "plan.json"
        result = self.launch("--headless", "--operation", "categorize", "--path", str(source),
                             "--review-only", "--review-file", str(plan), "--status-file", str(self.status))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assert_status_stream(result, "review_required")
        self.assertTrue(requests)
        entries = json.loads(plan.read_text(encoding="utf-8"))["entries"]
        self.assertEqual(entries[0]["category"], "Documents")
        self.assertTrue(source.exists())

    def test_portable_upgrade_ignores_old_local_dlls_and_keeps_api_analysis_usable(self):
        requests = self.start_api(lambda _: 'Documents')
        source = self.source / 'invoice.txt'
        source.write_text('Fixture', encoding='utf-8')
        stage = self.root / 'upgraded-app'
        shutil.copytree(self.directory, stage)
        old_runtime = stage / 'lib/ggml/wocuda'
        old_runtime.mkdir(parents=True, exist_ok=True)
        for name in ('llama.dll', 'llama-common.dll', 'ggml.dll', 'ggml-base.dll', 'ggml-cpu.dll', 'mtmd.dll'):
            (old_runtime / name).write_bytes(b'old incompatible DLL')
        for name in ('aifilesorter.exe', 'aifilesorter-bin.exe'):
            with self.subTest(name=name):
                result = self.launch('--headless', '--operation', 'categorize', '--path', str(source),
                                     '--review-only', '--status-file', str(self.status), app_path=stage / name)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assert_status_stream(result, 'review_required')
                self.assertIn('Ignoring incompatible local backends', result.stderr)
        self.assertTrue(requests)

    def test_installed_cpu_pack_provides_fallback_for_an_old_gpu_runtime(self):
        if self.cpu_pack is None:
            self.skipTest('Pass --cpu-pack to exercise real backend installation and CPU fallback.')
        stage = self.root / 'installed-app'
        shutil.copytree(self.directory, stage)
        destination = self.backend_directory(stage)
        install = subprocess.run(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                                  str(stage / 'Install-LocalBackends.ps1'), '-Backend', 'Cpu', '-Source', str(self.cpu_pack),
                                  '-InstallDirectory', str(destination), '-ManifestPath', str(stage / 'BackendPacks.json')],
                                 capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
        self.assertEqual(install.returncode, 0, install.stdout + install.stderr)
        old_gpu = stage / 'lib/ggml/wcuda'
        old_gpu.mkdir(parents=True)
        (old_gpu / 'llama.dll').write_bytes(b'old incompatible DLL')
        self.environment['AI_FILE_SORTER_GGML_DIR'] = str(old_gpu)
        self.environment['AI_FILE_SORTER_GPU_BACKEND'] = 'cuda'
        result = self.launch('--headless', '--operation', 'categorize', '--path', str(self.source),
                             '--review-only', '--status-file', str(self.status),
                             app_path=stage / 'aifilesorter-bin.exe')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, 'completed')
        expected = f"Loaded Windows ggml runtime from '{(destination / 'lib/ggml/wocuda').as_posix()}'"
        self.assertIn(expected, result.stderr.replace('\\', '/'))
        # Environment overrides also accept a trailing directory separator.
        self.environment['AI_FILE_SORTER_GGML_DIR'] = str(destination / 'lib/ggml/wocuda') + '/'
        self.environment['AI_FILE_SORTER_GPU_BACKEND'] = 'cpu'
        result = self.launch('--headless', '--operation', 'categorize', '--path', str(self.source),
                             '--review-only', '--status-file', str(self.status),
                             app_path=stage / 'aifilesorter-bin.exe')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_status_stream(result, 'completed')
        self.assertNotIn('Ignoring incompatible local backends', result.stderr)

    def test_image_api_analysis_uploads_an_image_and_suggests_a_name(self):
        def reply(request):
            content = request["messages"][0]["content"]
            return "A red boat on a quiet lake." if isinstance(content, list) else "red_boat_lake"

        requests = self.start_api(reply)
        # Small PNG fixture, decoded by the production image pipeline.
        source = self.source / "image.png"
        source.write_bytes(base64.b64decode(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+ip1sAAAAASUVORK5CYII="))
        plan = self.root / "plan.json"
        result = self.launch("--headless", "--operation", "rename", "--path", str(source),
                             "--review-only", "--review-file", str(plan), "--status-file", str(self.status))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assert_status_stream(result, "review_required")
        self.assertTrue(any(isinstance(request["messages"][0]["content"], list) for request in requests))
        entries = json.loads(plan.read_text(encoding="utf-8"))["entries"]
        self.assertEqual(entries[0]["suggestedName"], "red_boat_lake.png")
        self.assertTrue(source.exists())

    def test_missing_local_runtime_fails_with_setup_guidance(self):
        model = self.root / "fixture.gguf"
        model.write_bytes(b"GGUF")
        self.write_config("[Settings]\nLanguage=English\nLLMChoice=Custom\nSortingMode=GeneratedCategories\n"
                          "[LLMs]\nActiveCustomId=fixture\nCustomIds=fixture\n"
                          f"[LLM_fixture]\nName=Fixture\nPath={model.as_posix()}\n")
        source = self.source / "invoice.txt"
        source.write_text("Fixture", encoding="utf-8")
        result = self.launch("--headless", "--operation", "categorize", "--path", str(source),
                             "--review-only", "--status-file", str(self.status))
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assert_status_stream(result, "blocked")
        status = json.loads(self.status.read_text(encoding="utf-8"))
        self.assertEqual(status.get("actionRequired"), "select_llm")
        self.assertEqual(status.get("actionLabel"), "Select LLM")
        self.assertIn("Local backends are not installed", status["error"])
        self.assertIn("Install-LocalBackends.ps1", status["error"])
        self.assertTrue(source.is_file())
        self.assertEqual(source.read_text(encoding="utf-8"), "Fixture")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", required=True, type=Path)
    parser.add_argument("--cpu-pack", type=Path)
    parser.add_argument("--per-user-backends", action="store_true")
    arguments, test_arguments = parser.parse_known_args()
    WindowsLightTests.directory = arguments.directory.resolve()
    WindowsLightTests.app_path = WindowsLightTests.directory / "aifilesorter-bin.exe"
    WindowsLightTests.cpu_pack = arguments.cpu_pack.resolve() if arguments.cpu_pack else None
    WindowsLightTests.per_user_backends = arguments.per_user_backends
    unittest.main(argv=[sys.argv[0], *test_arguments])
