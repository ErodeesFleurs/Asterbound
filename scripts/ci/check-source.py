#!/usr/bin/env python3
"""Check or format changed lines or all tracked first-party C/C++ files."""

import argparse
import difflib
import os
import re
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

FORMAT_VERSION = "23.1.8"
SOURCE_SUFFIXES = {
    ".c",
    ".c++",
    ".c++m",
    ".cc",
    ".ccm",
    ".cpp",
    ".cppm",
    ".cxx",
    ".cxxm",
    ".h",
    ".h++",
    ".hh",
    ".hpp",
    ".hxx",
    ".inl",
    ".ipp",
    ".ixx",
    ".tcc",
    ".txx",
}
VENDORED_PREFIXES = ("source/extern/", "source/application/discord/", "lib/")
HUNK = re.compile(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@")
GENERATED_NAME = re.compile(r"\b(?:[A-Za-z_]\w*Result\d+|condition\d+)\b")


def git(root, *arguments):
    return os.fsdecode(subprocess.check_output(["git", "-C", str(root), *arguments]))


def source_files(root, git_paths):
    for name in git_paths.split("\0"):
        if (
            name.startswith(VENDORED_PREFIXES)
            or Path(name).suffix.lower() not in SOURCE_SUFFIXES
        ):
            continue
        path = root / name
        if not path.is_symlink() and path.is_file():
            yield name


def formatter_command():
    formatter = os.environ.get("CLANG_FORMAT", "clang-format")
    version = subprocess.check_output([formatter, "--version"], text=True)
    if not re.search(r"\bversion " + re.escape(FORMAT_VERSION) + r"\b(?!\.)", version):
        raise RuntimeError(
            f"Use clang-format {FORMAT_VERSION}; found {version.strip()}"
        )
    return [formatter, "--style=file", "--fallback-style=none"]


def changed_lines(root, base, name):
    patch = git(
        root,
        "--literal-pathspecs",
        "diff",
        "--no-ext-diff",
        "--no-color",
        "--unified=0",
        base,
        "--",
        name,
    )
    ranges = []
    removed_names = Counter()
    added_names = []
    line_number = None
    for line in patch.split("\n"):
        if match := HUNK.match(line):
            line_number = int(match[1])
            count = int(match[2]) if match[2] is not None else 1
            if count:
                ranges.append(f"--lines={line_number}:{line_number + count - 1}")
        elif line_number is not None:
            if line.startswith("-"):
                removed_names.update(GENERATED_NAME.findall(line[1:]))
            elif line.startswith("+"):
                added_names.extend(
                    (match[0], line_number)
                    for match in GENERATED_NAME.finditer(line[1:])
                )
                line_number += 1

    # An existing name can reappear in a different hunk after reflow. Report
    # only added occurrences not paired with a removal in the same file.
    failed = False
    for identifier, line_number in added_names:
        if removed_names[identifier]:
            removed_names[identifier] -= 1
        else:
            print(
                f"{name}:{line_number}: replace generated temporary '{identifier}' with a domain name",
                file=sys.stderr,
            )
            failed = True
    return ranges, failed


def format_changed(root, changes, apply):
    failed = False
    if changes:
        command = formatter_command()
        for name, ranges in changes:
            path = root / name
            original = path.read_bytes()
            formatted = subprocess.check_output([*command, *ranges, str(path)])
            if original != formatted:
                if apply:
                    path.write_bytes(formatted)
                else:
                    sys.stdout.writelines(
                        difflib.unified_diff(
                            original.decode("utf-8").splitlines(True),
                            formatted.decode("utf-8").splitlines(True),
                            name,
                            name,
                        )
                    )
                    failed = True
    print(
        f"{'Formatted' if apply else 'Checked'} changed lines in {len(changes)} C/C++ files."
    )
    return int(failed)


def format_all(root, apply):
    paths = [
        os.fsencode(root / name)
        for name in source_files(root, git(root, "ls-files", "-z", "--deduplicate"))
    ]
    if paths:
        command = formatter_command()
        command += ["-i"] if apply else ["--dry-run", "--Werror", "--ferror-limit=1"]
        if any(b"\n" in path for path in paths):
            raise RuntimeError(
                "clang-format --files cannot accept filenames containing a newline"
            )
        # One formatter process, without OS command-line length limits.
        with tempfile.TemporaryDirectory(prefix="asterbound-format-") as directory:
            file_list = Path(directory) / "sources"
            file_list.write_bytes(b"\n".join(paths) + b"\n")
            result = subprocess.run([*command, f"--files={file_list}"], check=False)
        if result.returncode:
            if not apply:
                print(
                    "Run scripts/format-source.sh --all --apply to format the working tree.",
                    file=sys.stderr,
                )
            return 1
    print(
        f"{'Formatted' if apply else 'Checked'} {len(paths)} tracked first-party C/C++ files."
    )
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--format-version",
        action="version",
        version=FORMAT_VERSION,
        help="print the required clang-format version and exit",
    )
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--check", action="store_true", help="report changes without writing (default)"
    )
    mode.add_argument("--apply", action="store_true", help="format in place")
    parser.add_argument(
        "--all",
        action="store_true",
        help="format or check every tracked first-party C/C++ file",
    )
    parser.add_argument(
        "--base",
        help="commit for changed lines (default: HEAD); with --all, also lint names introduced since this commit",
    )
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    changes = []
    failed = False
    if not args.all or args.base is not None:
        ref = "HEAD" if args.base is None else args.base
        base = git(
            root, "rev-parse", "--verify", "--end-of-options", ref + "^{commit}"
        ).strip()
        paths = git(root, "diff", "--name-only", "-z", "--diff-filter=ACMR", base, "--")
        for name in source_files(root, paths):
            if args.all and not GENERATED_NAME.search(
                (root / name).read_text(encoding="utf-8")
            ):
                continue  # The full formatter does not need per-file line ranges.
            ranges, names_failed = changed_lines(root, base, name)
            failed |= names_failed
            if ranges and not args.all:
                changes.append((name, ranges))

    result = (
        format_all(root, args.apply)
        if args.all
        else format_changed(root, changes, args.apply)
    )
    return result or int(failed)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, subprocess.CalledProcessError, RuntimeError) as error:
        print(f"Source quality check failed: {error}", file=sys.stderr)
        sys.exit(2)
