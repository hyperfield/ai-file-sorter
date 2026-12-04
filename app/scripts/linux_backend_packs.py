#!/usr/bin/env python3
"""Stage a Linux Light manifest and publish matching optional ZIP runtime packs."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import shutil
import zipfile

RUNTIMES = {"cpu": "wocuda", "cuda": "wcuda", "vulkan": "wvulkan"}
CORE = ("libllama.so.0", "libllama-common.so", "libggml.so.0", "libggml-base.so.0", "libggml-cpu.so", "libmtmd.so.0", "libaifs-chat.so")
ARCHIVE_DATE = (1980, 1, 1, 0, 0, 0)
ARCHIVE_FORMAT_VERSION = 1
COPY_CHUNK_BYTES = 1024 * 1024


def file_hash(path):
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        while chunk := handle.read(COPY_CHUNK_BYTES):
            digest.update(chunk)
    return digest.hexdigest()


def runtime_files(directory):
    for name in CORE:
        if not (directory / name).is_file():
            raise ValueError(f"Missing backend runtime artifact: {directory / name}. Build the Linux runtimes first.")
    return [path for path in sorted(directory.iterdir()) if path.is_file()
            and (".so" in path.name or path.name.startswith("LICENSE-"))]


def stage(source, destination):
    architecture = {"x86_64": "linux-x64", "aarch64": "linux-arm64"}.get(platform.machine())
    if not architecture:
        raise ValueError("Linux Light packs support x86_64 and aarch64.")
    runtimes = {}
    for backend, runtime in RUNTIMES.items():
        directory = source / backend / "bin"
        if not directory.exists() and backend != "cpu":
            continue
        runtimes[runtime] = [{"name": path.name, "size": path.stat().st_size, "sha256": file_hash(path)}
                             for path in runtime_files(directory)]
    manifest = {"schema_version": 1, "archive_format_version": ARCHIVE_FORMAT_VERSION,
                "architecture": architecture, "runtimes": runtimes}
    destination.mkdir(parents=True, exist_ok=True)
    (destination / "BackendPacks.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    shutil.copyfile(Path(__file__).with_name("install_local_backends.py"), destination / "install_local_backends.py")
    return manifest


def package(source, light_directory, output, backends, website=None, runtimes=RUNTIMES):
    manifest_path = light_directory / "BackendPacks.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    build_id = file_hash(manifest_path)
    reverse = {value: key for key, value in runtimes.items()}
    output.mkdir(parents=True, exist_ok=True)
    for backend in backends:
        archive_path = output / f"aifilesorter-backends-{manifest['architecture']}-{backend}.zip"
        with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for runtime in dict.fromkeys(("wocuda", runtimes[backend])):
                for entry in manifest["runtimes"][runtime]:
                    path = source / reverse[runtime] / "bin" / entry["name"]
                    if path.stat().st_size != entry["size"] or file_hash(path) != entry["sha256"]:
                        raise ValueError("Backend artifacts changed after the Light manifest was staged.")
                    info = zipfile.ZipInfo(f"{runtime}/{entry['name']}", ARCHIVE_DATE)
                    info.compress_type = zipfile.ZIP_DEFLATED
                    info.external_attr = (0o100644 if path.name.startswith("LICENSE-") else 0o100755) << 16
                    with path.open("rb") as reader, archive.open(info, "w") as writer:
                        shutil.copyfileobj(reader, writer, COPY_CHUNK_BYTES)
        if website:
            directory = website / manifest["architecture"] / build_id
            directory.mkdir(parents=True, exist_ok=True)
            target = directory / archive_path.name
            if target.exists() and file_hash(target) != file_hash(archive_path):
                raise ValueError("Refusing to replace an immutable backend archive.")
            if not target.exists():
                shutil.copyfile(archive_path, target)
        print(archive_path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[1] / "lib/precompiled")
    parser.add_argument("--light-directory", required=True, type=Path)
    parser.add_argument("--stage", action="store_true")
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[3] / "dist/ai-file-sorter/backend-packs")
    parser.add_argument("--website-directory", type=Path)
    parser.add_argument("--backends", nargs="+", choices=RUNTIMES, default=["cpu"])
    args = parser.parse_args()
    if args.stage:
        stage(args.source, args.light_directory)
    else:
        package(args.source, args.light_directory, args.output, args.backends, args.website_directory)


if __name__ == "__main__":
    main()
