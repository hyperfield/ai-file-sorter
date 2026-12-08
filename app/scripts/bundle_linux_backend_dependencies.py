#!/usr/bin/env python3
"""Bundle optional backend dependencies and their local license notices."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess

LIBRARY_PREFIXES = ("libopenblas", "libblas", "libgomp", "libgfortran", "libquadmath",
                    "libcudart", "libcublas", "libnvJitLink")


def package_owner(path):
    commands = (("dpkg-query", "-S", str(path)), ("rpm", "-qf", "--qf", "%{NAME}", str(path)),
                ("pacman", "-Qoq", str(path)))
    for command in commands:
        if not shutil.which(command[0]):
            continue
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode == 0 and result.stdout.strip():
            return result.stdout.splitlines()[0].split(": ")[0].split(":")[0].strip()
    return ""


def license_files(path):
    owner = package_owner(path)
    candidates = [Path("/usr/share/doc") / owner / "copyright"] if owner else []
    if owner:
        candidates.extend(sorted((Path("/usr/share/licenses") / owner).glob("*")))
    for parent in path.parents:
        if parent.name.lower().startswith("cuda"):
            candidates.extend(parent / name for name in ("EULA.txt", "LICENSE", "LICENSE.txt"))
    return [candidate for candidate in candidates if candidate.is_file()]


def dependencies(directory):
    libraries = sorted({path.resolve() for path in directory.glob("lib*.so*") if path.is_file()})
    result = {}
    for library in libraries:
        probe = subprocess.run(["ldd", str(library)], capture_output=True, text=True)
        for line in probe.stdout.splitlines():
            match = re.fullmatch(r"\s*(\S+) => (.+?)(?:\s+\(0x[0-9a-fA-F]+\))?", line)
            if not match or not match[1].startswith(LIBRARY_PREFIXES):
                continue
            if match[2] == "not found":
                raise RuntimeError(f"Cannot stage missing backend dependency: {match[1]}")
            result[match[1]] = Path(match[2]).resolve()
    return result


def bundle(directory):
    directory = directory.resolve()
    for name, source in dependencies(directory).items():
        notices = license_files(source)
        existing = list(directory.glob(f"LICENSE-{name}*.txt"))
        if not notices and not existing:
            raise RuntimeError(f"Add LICENSE-{name}.txt to {directory} before distributing this runtime.")
        destination = directory / name
        if destination.resolve() != source:
            if destination.is_symlink():
                destination.unlink()
            shutil.copyfile(source, destination)
        for index, notice in enumerate(notices):
            shutil.copyfile(notice, directory / f"LICENSE-{name}-{index}.txt")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    bundle(args.directory)


if __name__ == "__main__":
    main()
