#!/usr/bin/env python3
"""Developer CLI: verify and transactionally install Linux/macOS backend ZIPs with the app closed."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import re
import shutil
import sys
import tempfile
import zipfile

RUNTIMES = {"cpu": "wocuda", "cuda": "wcuda", "vulkan": "wvulkan", "metal": "wmetal"}
COPY_CHUNK_BYTES = 1024 * 1024


def expected_files(manifest, backend):
    architectures = {"arm64": "macos-arm64", "x86_64": "macos-x64"} if sys.platform == "darwin" else {"x86_64": "linux-x64", "aarch64": "linux-arm64"}
    architecture = architectures.get(platform.machine())
    if manifest.get("schema_version") != 1 or manifest.get("architecture") != architecture:
        raise ValueError("This backend manifest does not match the system architecture.")
    allowed = ("cpu", "metal") if sys.platform == "darwin" else ("cpu", "cuda", "vulkan")
    if backend not in allowed:
        raise ValueError("This backend is not supported on the current platform.")
    expected = {}
    for runtime in dict.fromkeys(("wocuda", RUNTIMES[backend])):
        entries = manifest.get("runtimes", {}).get(runtime, [])
        if not entries:
            raise ValueError(f"The manifest has no matching {backend} runtime.")
        for entry in entries:
            name, digest, size = entry["name"], entry["sha256"], entry["size"]
            if (not re.fullmatch(r"[A-Za-z0-9_.+-]+", name) or name in (".", "..")
                    or not re.fullmatch(r"[a-fA-F0-9]{64}", digest) or not isinstance(size, int) or size < 0):
                raise ValueError("Invalid backend manifest entry.")
            key = f"{runtime}/{name}"
            if key in expected:
                raise ValueError("Duplicate backend manifest entry.")
            expected[key] = entry
    return expected


def extract_verified(archive, work, expected):
    with zipfile.ZipFile(archive) as source:
        seen = set()
        for member in source.infolist():
            entry = expected.get(member.filename)
            file_type = (member.external_attr >> 16) & 0o170000
            if (not entry or member.filename in seen or member.file_size != entry["size"]
                    or member.flag_bits & 1 or (member.create_system == 3 and file_type not in (0, 0o100000))):
                raise ValueError(f"Unexpected or incomplete backend archive entry: {member.filename}")
            seen.add(member.filename)
            destination = work / member.filename
            destination.parent.mkdir(parents=True, exist_ok=True)
            digest = hashlib.sha256()
            with source.open(member) as reader, destination.open("xb") as writer:
                while chunk := reader.read(COPY_CHUNK_BYTES):
                    digest.update(chunk)
                    writer.write(chunk)
            if digest.hexdigest() != entry["sha256"].lower():
                raise ValueError(f"Backend checksum mismatch: {member.filename}. Use the pack supplied with this Light build.")
            destination.chmod(0o644 if destination.name.startswith("LICENSE-") else 0o755)
        if seen != expected.keys():
            raise ValueError("Backend archive is missing required files.")


def publish(work, runtime_root, runtimes):
    committed, backups = [], []
    try:
        for runtime in runtimes:
            target = runtime_root / runtime
            if target.is_symlink():
                raise ValueError("Backend installation directories must not be symbolic links.")
            if target.exists():
                target.rename(work / f"previous-{runtime}")
                backups.append(runtime)
            (work / runtime).rename(target)
            committed.append(runtime)
    except Exception:
        for runtime in committed:
            shutil.rmtree(runtime_root / runtime)
        for runtime in backups:
            (work / f"previous-{runtime}").rename(runtime_root / runtime)
        raise


def install(archive, manifest_path, install_directory, backend):
    import fcntl
    manifest = json.loads(Path(manifest_path).read_text(encoding="utf-8-sig"))
    expected = expected_files(manifest, backend)
    root = Path(install_directory).resolve()
    runtime_root = root / "lib/ggml"
    if not runtime_root.resolve().is_relative_to(root):
        raise ValueError("Backend installation is outside the selected storage directory.")
    runtime_root.mkdir(parents=True, exist_ok=True)
    with (root / "backend-install.lock").open("a+b") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise ValueError("Close AI File Sorter before changing installed backends.") from error
        work = Path(tempfile.mkdtemp(prefix=".install-", dir=runtime_root))
        published = False
        try:
            extract_verified(archive, work, expected)
            publish(work, runtime_root, dict.fromkeys(key.split("/")[0] for key in expected))
            published = True
        finally:
            # Preserve backups if rollback itself failed.
            if published or not any(work.glob("previous-*")):
                shutil.rmtree(work)
    print("Backend installed. Restart AI File Sorter to use local models.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", required=True, choices=RUNTIMES)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--install-directory", required=True, type=Path)
    args = parser.parse_args()
    try:
        install(args.source, args.manifest, args.install_directory, args.backend)
    except (ValueError, OSError, zipfile.BadZipFile) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
