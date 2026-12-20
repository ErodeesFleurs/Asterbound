"""Fail closed unless the dispatch selects a complete Build for this exact checkout."""

import json
import os
import re
import subprocess
import sys
from pathlib import Path

REQUIRED_JOBS = {
    "Fast source checks",
    "Build Asterbound Windows x64",
    "Build Asterbound Linux x86_64",
    "Build Asterbound Linux arm64",
    "Build Asterbound macOS arm64",
}


def api(path):
    return json.loads(subprocess.check_output(["gh", "api", path]))


def check(version, run_id):
    if version != json.loads(Path("version.json").read_text())["version"]:
        raise ValueError("requested version differs from version.json")
    if not re.fullmatch(r"[1-9][0-9]*", run_id):
        raise ValueError("expected a numeric Build run ID")

    repo = os.environ["GITHUB_REPOSITORY"]
    path = f"repos/{repo}/actions/runs/{run_id}"
    run = api(path)
    if not (
        run["path"] == ".github/workflows/build.yml"
        and run["event"] in ("push", "workflow_dispatch")
        and run["head_repository"]["full_name"] == repo
        and run["head_branch"] == "main"
        and run["head_sha"] == os.environ["GITHUB_SHA"]
        and run["status"] == "completed"
        and run["conclusion"] == "success"
    ):
        raise ValueError("expected a successful main Build at the exact dispatch SHA")
    jobs = api(path + "/jobs?per_page=100")["jobs"]
    missing = REQUIRED_JOBS - {j["name"] for j in jobs if j["conclusion"] == "success"}
    if missing:
        raise ValueError("missing successful Build jobs: " + ", ".join(sorted(missing)))
    print(f"Verified Build {run_id} at {run['head_sha']} for v{version}")


if __name__ == "__main__":
    check(*sys.argv[1:])
