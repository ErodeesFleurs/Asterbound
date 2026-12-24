#!/usr/bin/env python3
r"""Measure resolved build plans and built products without rebuilding or running them.

Example (use distinct basenames for each input in a group):
  python3 scripts/ci/dependency-baseline.py --plan plans/*.log \
      --nix result-server result-default result-full --archive *.tar.zst > baseline.json

Use English vcpkg install --dry-run logs with empty install roots. A plan counts
port/triplet pairs including host build tools, not linked libraries. ELF NEEDED
entries exclude static code and dlopen. Nix closure sizes are deduplicated NAR
bytes including the output itself; closures of separate products overlap.
"""

import argparse
import hashlib
import json
import mmap
import os
import re
import shutil
import subprocess
from pathlib import Path


def plan(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    start = lines.index("The following packages will be built and installed:") + 1
    if any("already installed" in line for line in lines[:start]):
        raise ValueError(f"{path}: use an empty install root")
    packages = {}
    footer = "Additional packages (*) will be modified to complete this operation."
    for line in lines[start:]:
        if line == footer:
            break
        match = re.fullmatch(
            r"  ([ *]) ([\w-]+)(?:\[([^]]+)\])?:([\w-]+)@(\S+) -- (.+)", line
        )
        if not match:
            raise ValueError(f"{path}: unexpected plan row: {line}")
        mark, name, features, triplet, version, source = match.groups()
        key = f"{name}:{triplet}"
        if key in packages:
            raise ValueError(f"{path}: duplicate {key}")
        packages[key] = {
            "direct": mark != "*",
            "version": version,
            "features": features.split(",") if features else [],
            "source": source if source.startswith("git+") else Path(source).name,
        }
    else:
        raise ValueError(f"{path}: incomplete plan (missing footer)")
    direct = sum(p["direct"] for p in packages.values())
    return {
        "direct": direct,
        "transitive": len(packages) - direct,
        "packages": packages,
    }


def artifact(path):
    with path.open("rb") as stream:
        return {
            "bytes": path.stat().st_size,
            "sha256": hashlib.file_digest(stream, "sha256").hexdigest(),
        }


def elf(path, payload):
    reader = shutil.which("llvm-readelf") or "readelf"
    text = subprocess.check_output(
        [reader, "-W", "-h", "-d", "-S", path.resolve(strict=True)],
        text=True,
        env={**os.environ, "LC_ALL": "C"},
    )
    sections = re.findall(
        r"^\s*\[\s*\d+\]\s+(\.\S+)\s+\S+\s+\w+\s+\w+\s+([\da-fA-F]+)\s",
        text,
        re.MULTILINE,
    )
    result = {
        **artifact(path),
        "machine": next(
            line.split(":", 1)[1].strip()
            for line in text.splitlines()
            if line.lstrip().startswith("Machine:")
        ),
        "needed": sorted(re.findall(r"\(NEEDED\).*?\[(.*?)\]", text)),
        "sections": {name: int(size, 16) for name, size in sections},
    }
    if payload is not None:
        with (
            path.open("rb") as stream,
            mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as data,
        ):
            offset = data.find(payload)
            result["payload_offset"] = offset if offset >= 0 else None
    return result


def nix_package(path, payload):
    root = path.resolve(strict=True)
    info = json.loads(
        subprocess.check_output(
            [
                "nix",
                "path-info",
                "--offline",
                "--recursive",
                "--closure-size",
                "--json",
                "--json-format",
                "1",
                root,
            ]
        )
    )
    output = info[str(root)]
    binaries = {}
    for directory in (root / "libexec", root / "bin"):
        for binary in directory.glob("*"):
            if binary.is_symlink() or not binary.is_file():
                continue
            with binary.open("rb") as stream:
                if stream.read(4) == b"\x7fELF":
                    binaries[str(binary.relative_to(root))] = elf(binary, payload)
    if not binaries:
        raise ValueError(f"{root}: no installed Linux executables")
    return {
        "output": str(root),
        "nar_bytes": output["narSize"],
        "closure_bytes": output["closureSize"],
        "references": sorted(output["references"]),
        "closure": {key: value["narSize"] for key, value in info.items()},
        "binaries": binaries,
    }


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--plan", type=Path, nargs="+")
    parser.add_argument("--nix", type=Path, nargs="+")
    parser.add_argument("--elf", type=Path, nargs="+")
    parser.add_argument("--archive", type=Path, nargs="+")
    parser.add_argument(
        "--payload",
        type=Path,
        help="locate an exact static data blob in each ELF (null if absent)",
    )
    args = parser.parse_args()
    report = {}
    payload = None
    if args.payload:
        if not (args.nix or args.elf) or not args.payload.stat().st_size:
            parser.error("--payload needs a nonempty blob and --elf or --nix")
        report["payload"] = artifact(args.payload)
        payload = args.payload.read_bytes()
    for name, measure in (
        ("plan", plan),
        ("archive", artifact),
        ("elf", elf),
        ("nix", nix_package),
    ):
        paths = getattr(args, name)
        if not paths:
            continue
        if len({path.name for path in paths}) != len(paths):
            parser.error(f"--{name}: duplicate basename")
        extra = (payload,) if name in ("nix", "elf") else ()
        report[name] = {path.name: measure(path, *extra) for path in paths}
    if not report:
        parser.error("provide at least one plan, Nix output, ELF file or archive")
    print(json.dumps(report, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
