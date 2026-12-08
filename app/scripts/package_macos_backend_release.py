#!/usr/bin/env python3
"""Package a complete immutable backend release matching existing macOS Light builds."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import macos_backend_packs as packs


def manifest_path(directory):
    """Locate sealed bundle metadata or the manifest beside a loose executable."""
    if directory.suffix.lower() == ".app":
        return directory / "Contents/Resources/BackendPacks.json"
    if directory.name == "MacOS" and directory.parent.name == "Contents":
        return directory.parent / "Resources/BackendPacks.json"
    return directory / "BackendPacks.json"


def read_release(directories):
    """Require byte-identical supported manifests before creating output files."""
    if not directories:
        raise ValueError("At least one macOS Light build is required.")
    paths = [manifest_path(directory) for directory in directories]
    contents = paths[0].read_bytes()
    if any(path.read_bytes() != contents for path in paths[1:]):
        raise ValueError("The macOS Light builds have different backend manifests.")
    manifest = json.loads(contents)
    if (not isinstance(manifest, dict) or manifest.get("schema_version") != 1 or manifest.get("archive_format_version") != 1
            or manifest.get("architecture") not in packs.ARCHITECTURES.values()):
        raise ValueError("The Light builds need a supported macOS backend manifest.")
    runtimes = manifest.get("runtimes")
    if (not isinstance(runtimes, dict) or "wocuda" not in runtimes
            or set(runtimes) - set(packs.RUNTIMES.values())):
        raise ValueError("The macOS manifest requires CPU fallback and only CPU/Metal runtimes.")
    return paths, contents, manifest


def safe_filename(name):
    """Accept only a single regular runtime filename, never an archive path."""
    return (isinstance(name, str) and bool(name) and name not in (".", "..")
            and Path(name).name == name and "\\" not in name)


def runtime_entries(entries, runtime):
    """Validate the manifest inventory and required inference libraries."""
    if not isinstance(entries, list) or not entries:
        raise ValueError(f"Missing runtime metadata: {runtime}")
    result = {}
    for entry in entries:
        if not isinstance(entry, dict):
            raise ValueError(f"Invalid runtime metadata: {runtime}")
        name = entry.get("name")
        if not safe_filename(name) or name in result:
            raise ValueError(f"Unsafe or duplicate runtime filename: {runtime}/{name}")
        result[name] = entry
    required = set(packs.CORE)
    if runtime == "wmetal":
        required.add("libggml-metal.dylib")
    if not required.issubset(result):
        raise ValueError(f"Incomplete {runtime} runtime metadata: {sorted(required - result.keys())}")
    return result


def validate_runtime(directory, architecture, runtime, entries):
    """Audit signed Mach-O files and compare every byte identity with the Light build."""
    expected = runtime_entries(entries, runtime)
    actual = {path.name: path for path in packs.runtime_files(directory, architecture)}
    if actual.keys() != expected.keys():
        raise ValueError(f"Runtime file inventory differs from the Light manifest: {directory}")
    for name, path in actual.items():
        entry = expected[name]
        if path.stat().st_size != entry.get("size") or packs.file_hash(path) != entry.get("sha256"):
            raise ValueError(f"Runtime changed since the Light build was staged: {path}")


def require_new_release(directory):
    """Refuse to replace an existing immutable release, including a dangling link."""
    if directory.exists() or directory.is_symlink():
        raise ValueError(f"Backend packs already exist for this build: {directory}")


def package_release(directories, source=None, output=None):
    """Publish all advertised CPU/Metal packs together without changing signed builds."""
    manifests, contents, manifest = read_release(directories)
    architecture = manifest["architecture"]
    machine = next(key for key, value in packs.ARCHITECTURES.items() if value == architecture)
    source = source or packs.artifact_root() / "macos-backend-runtime" / machine
    output = output or packs.artifact_root() / "backend-packs"
    build_id = hashlib.sha256(contents).hexdigest()
    release = output / architecture / build_id
    require_new_release(release)
    backends = [backend for backend, runtime in packs.RUNTIMES.items() if runtime in manifest["runtimes"]]
    for backend in backends:
        runtime = packs.RUNTIMES[backend]
        validate_runtime(source / backend / "bin", machine, runtime, manifest["runtimes"][runtime])
    release.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".staging-", dir=release.parent) as temporary:
        staging = Path(temporary)
        packs.package(source, manifests[0].parent, staging, backends)
        if any(path.read_bytes() != contents for path in manifests):
            raise ValueError("A Light build manifest changed during packaging.")
        require_new_release(release)
        staging.rename(release)
    return release


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--light-directory", "--light-bundle", dest="directories", type=Path,
                        action="append", required=True,
                        help="Existing Light .app or executable directory; repeat to require matching builds.")
    parser.add_argument("--source", type=Path, help="Prepared signed CPU/Metal runtime source directory.")
    parser.add_argument("--output-directory", type=Path,
                        help="Release root (default: external artifact root/backend-packs).")
    args = parser.parse_args()
    release = package_release(args.directories, args.source, args.output_directory)
    print(f"Created the macOS Light release packs in {release}")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
