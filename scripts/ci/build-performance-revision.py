#!/usr/bin/env python3
"""Configure and build one revision's asset-free performance gate targets.

Run this inside the revision's Nix development shell. Both revisions use the
same headless RelWithDebInfo configuration, fixed Link job limit and pinned
compiler/toolchain, while each keeps its own build and binary output tree.
"""

import argparse
import os
import subprocess
import sys
from pathlib import Path

TARGETS = (
    "core_benchmarks",
    "worker_benchmarks",
    "game_logic_tests",
    "simulation_boundary_tests",
)


def run(command, cwd=None, env=None):
    print("+", " ".join(str(item) for item in command), flush=True)
    subprocess.run(command, cwd=cwd, env=env, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, help="repository source directory")
    parser.add_argument("--build", required=True, help="fresh CMake binary directory")
    parser.add_argument("--output", required=True, help="directory for built binaries")
    parser.add_argument("--revision", required=True, help="source commit identifier")
    parser.add_argument("--targets", nargs="+", default=list(TARGETS))
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    args = parser.parse_args()

    source = Path(args.source).resolve()
    build = Path(args.build).resolve()
    output = Path(args.output).resolve()
    if not (source / "CMakeLists.txt").is_file():
        raise SystemExit(f"not a source tree: {source}")
    if args.jobs < 1:
        raise SystemExit("--jobs must be positive")
    output.mkdir(parents=True, exist_ok=True)
    build.mkdir(parents=True, exist_ok=True)

    environment = os.environ.copy()
    environment.pop("GITHUB_TOKEN", None)
    environment.pop("GH_TOKEN", None)
    environment.pop("GITHUB_ENV", None)
    environment.pop("GITHUB_OUTPUT", None)
    environment.pop("GITHUB_STEP_SUMMARY", None)
    environment.pop("GITHUB_PATH", None)
    if not environment.get("XCLANG_ROOT"):
        raise SystemExit(
            "XCLANG_ROOT is missing; run inside the revision's Nix development shell"
        )

    configure = [
        "cmake",
        "-S",
        str(source),
        "-B",
        str(build),
        "-G",
        "Ninja",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        "-DSTAR_DEBUG_SYMBOL_LEVEL=minimal",
        f"-DFETCHCONTENT_SOURCE_DIR_STAR_LUA={environment['FETCHCONTENT_SOURCE_DIR_STAR_LUA']}",
        f"-DSTAR_SOURCE_IDENTIFIER={args.revision}",
        "-DSTAR_BUILD_GUI=OFF",
        "-DSTAR_BUILD_QT_TOOLS=OFF",
        "-DSTAR_ENABLE_STEAM_INTEGRATION=OFF",
        "-DSTAR_ENABLE_DISCORD_INTEGRATION=OFF",
        "-DBUILD_TESTING=ON",
        "-DSTAR_BUILD_BENCHMARKS=ON",
        "-DSTAR_LINK_JOBS=1",
        f"-DCMAKE_RUNTIME_OUTPUT_DIRECTORY={output}",
    ]
    run(configure, cwd=environment.get("PWD"), env=environment)
    run(
        [
            "cmake",
            "--build",
            str(build),
            "--target",
            *args.targets,
            "--parallel",
            str(args.jobs),
        ],
        cwd=environment.get("PWD"),
        env=environment,
    )
    missing = [target for target in args.targets if not (output / target).is_file()]
    if missing:
        raise SystemExit(
            f"build completed without expected binaries: {', '.join(missing)}"
        )
    print(f"Built {', '.join(args.targets)} in {output}", flush=True)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except subprocess.CalledProcessError as error:
        print(
            f"build-performance-revision: command failed with exit {error.returncode}",
            file=sys.stderr,
        )
        sys.exit(error.returncode or 1)
