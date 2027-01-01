#!/usr/bin/env python3
"""Compare one combined Asterbound scan, retaining per-target diagnostic multiplicity."""

import argparse
import hashlib
import json
import os
import subprocess
import sys
from collections import Counter

import lint_artifact as artifact
import lint_report as native

ROOT = native.ROOT
BASELINE = ROOT / "scripts/ide/flows.baseline"
REPORT = ROOT / "build/flows.json"
SUMMARY = ROOT / "build/flows.md"
INVENTORY = ROOT / "build/flow-inventory.json"


def blocking(item):
    # Unknown expected states, reentrancy, ownership, protocol limits and stack
    # deltas all require context. Keep test and benchmark probes visible too.
    if item["unit"].startswith(("source/test/", "source/benchmark/")):
        return False
    return item["check"] == "asterbound-fast-math" or (
        item["check"] == "asterbound-lua-stack"
        and item["message"].startswith("Lua string ")
    )


def inventory(report):
    counts = {check: Counter() for check in report["checks"]}
    errors = Counter()
    sites = {}
    examples = Counter()
    for item in report["findings"]:

        def absolute(loc):
            return dict(loc, file=str(ROOT / loc["file"]))

        key = native.fingerprint(
            dict(absolute(item), notes=[absolute(n) for n in item["notes"]])
        )
        key = f"{item['unit']}\t{item['target']}\t{key}"
        check = item["check"]
        counts[check][key] += 1
        if item["unit"].startswith(("source/test/", "source/benchmark/")):
            examples[check] += 1
        if blocking(item):
            errors[check, key] += 1
        sites[check, key] = item
    return counts, errors, sites, examples


def config():
    ide = ROOT / "scripts/ide"
    paths = [
        ide / name
        for name in (
            "check-borrows.py",
            "flow-check.nix",
            "flow_gate.py",
            "lint_report.py",
        )
    ]
    paths.extend(sorted(ide.glob("*.cpp")))
    paths.extend([ROOT / "flake.lock", ROOT / ".clang-tidy"])
    return hashlib.sha256(
        b"".join(hashlib.sha256(p.read_bytes()).digest() for p in paths)
    ).hexdigest()


def previous():
    try:
        payload = json.loads(artifact.DOWNLOAD.read_text())
        if (
            payload["origin"] != json.loads(artifact.SOURCE.read_text())
            or payload["flows"]["config"] != config()
        ):
            return None
        checks = payload["flows"]["checks"]
        if not isinstance(checks, dict) or any(
            not isinstance(rows, dict)
            or any(type(n) is not int or n <= 0 for n in rows.values())
            for rows in checks.values()
        ):
            return None
        return {check: Counter(rows) for check, rows in checks.items()}
    except (OSError, ValueError, KeyError, TypeError):
        return None


def compare(report, full, known, prior, *, candidate=None):
    counts, errors, sites, examples = inventory(report)
    if full and candidate is not None:
        candidate.write_text(
            "".join(f"{check}\t{key}\n" for check, key in sorted(errors.elements()))
        )
    added = errors - known
    stale = known - errors if full else Counter()
    lines = [
        "## Asterbound flow checks",
        "",
        (f"{'Full' if full else 'Incremental'}: {len(report['units'])} files. "
        "Counts include distinct targets. — means no comparable inventory."),
        "",
        "| Check | Total | Tests/benchmarks | New | Resolved | New blocking |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for check, current in sorted(counts.items()):
        old = prior.get(check) if prior is not None else None
        new = (current - old).total() if old is not None else "—"
        resolved = (old - current).total() if full and old is not None else "—"
        blocked = sum(n for (rule, _), n in added.items() if rule == check)
        lines.append(
            f"| `{check}` | {current.total()} | {examples[check]} | {new} | {resolved} | {blocked} |"
        )
    lines.append("")
    for key in sorted(added)[:30]:
        row = sites[key]
        lines.append(
            f"- Blocking: `{row['file']}:{row['line']}` ({row['check']}, {row['target']})"
        )
    if stale:
        lines.append(
            f"- {stale.total()} stale blocking entries. Review scripts/ide/flows.baseline."
        )
    return "\n".join(lines) + "\n", counts, bool(added or stale)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base")
    parser.add_argument("--cache", action="store_true")
    parser.add_argument("--ci", action="store_true")
    args = parser.parse_args()
    os.chdir(ROOT)
    SUMMARY.unlink(missing_ok=True)
    INVENTORY.unlink(missing_ok=True)
    candidate = ROOT / "build/flows.baseline"
    candidate.unlink(missing_ok=True)
    cmd = [sys.executable, "-B", "scripts/ide/check-borrows.py", "--flows"]
    if args.base:
        cmd.extend(["--base", args.base])
    if args.cache:
        cmd.append("--cache")
    subprocess.run(cmd, check=True)
    if args.base and not REPORT.exists():
        SUMMARY.write_text("## Asterbound flow checks\n\nNo affected native inputs.\n")
        return
    report = json.loads(REPORT.read_text())
    known = Counter()
    for line in BASELINE.read_text().splitlines():
        check, key = line.split("\t", 1)
        if check not in report["checks"] or key.count("\t") != 4:
            raise SystemExit("Invalid scripts/ide/flows.baseline entry")
        known[check, key] += 1
    full = not args.base
    text, counts, blocked = compare(
        report, full, known, previous() if args.ci else None, candidate=candidate
    )
    SUMMARY.write_text(text)
    print(text)
    if full:
        data = {"config": config(), "checks": counts}
        INVENTORY.write_text(json.dumps(data, sort_keys=True) + "\n")
        if (
            args.ci
            and os.environ.get("GITHUB_EVENT_NAME") in ("schedule", "workflow_dispatch")
            and not blocked
        ):
            payload = json.loads(artifact.EXPORT.read_text())
            payload["flows"] = data
            artifact.EXPORT.write_text(json.dumps(payload, sort_keys=True) + "\n")
    if blocked:
        raise SystemExit("Review flow diagnostic changes in build/flows.json")


if __name__ == "__main__":
    main()
