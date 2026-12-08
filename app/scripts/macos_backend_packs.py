#!/usr/bin/env python3
"""Normalize/sign macOS optional runtimes, stage Light metadata, and publish immutable packs."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess

from linux_backend_packs import file_hash, package as package_zip
from macos_bundle_runtime import inspect, is_system, run

RUNTIMES = {"cpu": "wocuda", "metal": "wmetal"}
CORE = ("libllama.dylib", "libllama-common.dylib", "libggml.dylib", "libggml-base.dylib",
        "libggml-cpu.dylib", "libmtmd.dylib", "libaifs-chat.dylib")
ARCHITECTURES = {"arm64": "macos-arm64", "x86_64": "macos-x64"}


def artifact_root():
    return Path(os.environ.get("AI_FILE_SORTER_DIST_DIR") or Path.home() / "projects/dist/ai-file-sorter")


def runtime_aliases(source):
    """Choose one unversioned identity per image before mutating any copies."""
    aliases, originals = {}, {}
    for path in sorted(source.glob("*.dylib")):
        original = path.resolve()
        # Prefer the unversioned public name for every alias of the same image.
        name = originals.setdefault(original, path.name)
        if path.name in CORE or path.name.count(".") < name.count("."):
            originals[original] = path.name
    for path in source.glob("*.dylib"):
        aliases[path.name] = originals[path.resolve()]
    return aliases, originals


def normalize_image(path, aliases, architecture, identity, hardened):
    image = inspect(path)
    if architecture not in run("lipo", "-archs", str(path)).split():
        raise ValueError(f"Architecture mismatch: {path}")
    run("install_name_tool", "-id", "@rpath/" + path.name, str(path))
    for dependency in image.dependencies:
        if is_system(dependency):
            continue
        target = aliases.get(Path(dependency).name)
        if not target:
            raise ValueError(f"Unstaged non-system runtime dependency: {path} -> {dependency}")
        run("install_name_tool", "-change", dependency, "@loader_path/" + target, str(path))
    for value in image.rpaths:
        run("install_name_tool", "-delete_rpath", value, str(path))
    run("install_name_tool", "-add_rpath", "@loader_path", str(path))
    options = ("--options", "runtime", "--timestamp") if hardened else ()
    run("codesign", "--force", "--sign", identity, *options, str(path))
    run("codesign", "--verify", "--strict", str(path))


def normalize(source, destination, architecture, identity="-", hardened=False):
    """Flatten aliases before rewriting, then sign the final bytes exactly once."""
    if destination.exists():
        raise ValueError(f"Runtime staging destination already exists: {destination}")
    destination.mkdir(parents=True)
    aliases, originals = runtime_aliases(source)
    for original, name in originals.items():
        shutil.copyfile(original, destination / name)
    # Optional runtimes built here intentionally have no non-system dependencies
    # besides these images. Fail instead of accidentally shipping a Homebrew ABI.
    for path in sorted(destination.glob("*.dylib")):
        normalize_image(path, aliases, architecture, identity, hardened)


def audit_dependency(dependency, directory):
    if is_system(dependency):
        return
    suffix = dependency.removeprefix("@loader_path/")
    if (not dependency.startswith("@loader_path/") or Path(suffix).name != suffix
            or not (directory / suffix).is_file()):
        raise ValueError(f"Non-relocatable backend dependency: {directory} -> {dependency}")


def audit_image(path, architecture):
    if architecture not in run("lipo", "-archs", str(path)).split():
        raise ValueError(f"Architecture mismatch: {path}")
    run("codesign", "--verify", "--strict", str(path))
    image = inspect(path)
    if image.identity != "@rpath/" + path.name or any(value != "@loader_path" for value in image.rpaths):
        raise ValueError(f"Non-relocatable backend identity or rpath: {path}")
    for dependency in image.dependencies:
        audit_dependency(dependency, path.parent)


def runtime_files(directory, architecture):
    for name in CORE:
        if not (directory / name).is_file() or (directory / name).is_symlink():
            raise ValueError(f"Missing normalized backend runtime artifact: {directory / name}. Build the macOS Light runtimes first.")
    files = sorted(directory.iterdir())
    for path in files:
        if not path.is_file() or path.is_symlink():
            raise ValueError(f"Backend runtime must contain flat regular files: {path}")
        if path.suffix == ".dylib":
            audit_image(path, architecture)
        elif not path.name.startswith("LICENSE-"):
            raise ValueError(f"Unexpected backend runtime resource: {path}")
    return files


def stage(source, destination, architecture=None):
    architecture = architecture or platform.machine()
    if architecture not in ARCHITECTURES:
        raise ValueError("macOS Light packs support arm64 and x86_64, in separate releases.")
    runtimes = {}
    for backend, runtime in RUNTIMES.items():
        directory = source / backend / "bin"
        if not directory.exists() and backend != "cpu":
            continue
        runtimes[runtime] = [{"name": path.name, "size": path.stat().st_size, "sha256": file_hash(path)}
                             for path in runtime_files(directory, architecture)]
    manifest = {"schema_version": 1, "archive_format_version": 1,
                "architecture": ARCHITECTURES[architecture], "runtimes": runtimes}
    destination.mkdir(parents=True, exist_ok=True)
    (destination / "BackendPacks.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    shutil.copyfile(Path(__file__).with_name("install_local_backends.py"), destination / "install_local_backends.py")
    return manifest


def package(source, light_directory, output, backends, website=None):
    manifest = json.loads((light_directory / "BackendPacks.json").read_text(encoding="utf-8"))
    if manifest.get("architecture") not in ARCHITECTURES.values():
        raise ValueError("Not a macOS Light backend manifest.")
    package_zip(source, light_directory, output, backends, website, runtimes=RUNTIMES)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arch", choices=ARCHITECTURES, default=platform.machine())
    parser.add_argument("--source", type=Path)
    parser.add_argument("--light-directory", type=Path)
    parser.add_argument("--stage", action="store_true")
    parser.add_argument("--normalize", type=Path, help="Stage/sign a built runtime into --source")
    parser.add_argument("--signing-identity", default="-")
    parser.add_argument("--hardened-runtime", action="store_true")
    parser.add_argument("--output", type=Path, default=artifact_root() / "backend-packs")
    parser.add_argument("--website-directory", type=Path)
    parser.add_argument("--backends", nargs="+", choices=RUNTIMES, default=["cpu"])
    args = parser.parse_args()
    source = args.source or artifact_root() / "macos-backend-runtime" / args.arch
    if args.hardened_runtime and args.signing_identity == "-":
        parser.error("Hardened distribution requires a Developer ID signing identity for the app and backends.")
    if args.normalize:
        normalize(args.normalize, source, args.arch, args.signing_identity, args.hardened_runtime)
    elif not args.light_directory:
        parser.error("--light-directory is required")
    elif args.stage:
        stage(source, args.light_directory, args.arch)
    else:
        package(source, args.light_directory, args.output, args.backends, args.website_directory)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
