#!/usr/bin/env python3
"""Run the simulation replay and boundary tests as an asset-free CI gate.

The gate creates a private minimal boot configuration without owned game
assets, runs `game_tests --gtest_filter=SimulationDifferential.*` and the complete
`simulation_boundary_tests` executable, and validates their GoogleTest JSON
reports. A filter matching zero tests or any disabled/error test fails closed.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import time

SENSITIVE_ENV = {
    "GITHUB_TOKEN",
    "GH_TOKEN",
    "ACTIONS_RUNTIME_TOKEN",
    "ACTIONS_ID_TOKEN_REQUEST_TOKEN",
    "ACTIONS_ID_TOKEN_REQUEST_URL",
    "GITHUB_ENV",
    "GITHUB_OUTPUT",
    "GITHUB_STEP_SUMMARY",
    "GITHUB_PATH",
    "ASTERBOUND_ASSETS",
    "STAR_TEST_ASSETS",
}


class GateError(ValueError):
    pass


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def parse_gtest_report(path, label, required_prefix=None):
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise GateError(f"{label} did not produce valid GoogleTest JSON: {error}")
    if not isinstance(data, dict):
        raise GateError(f"{label} GoogleTest JSON is not an object")
    counts = {}
    for key in ("tests", "failures", "errors", "disabled"):
        value = data.get(key, 0)
        if isinstance(value, bool) or not isinstance(value, int) or value < 0:
            raise GateError(f"{label} has invalid GoogleTest count {key}")
        counts[key] = value
    names = []
    failed = []
    disabled = []
    suites = data.get("testsuites", [])
    if not isinstance(suites, list):
        raise GateError(f"{label} GoogleTest JSON lacks testsuites")
    for suite in suites:
        if not isinstance(suite, dict):
            continue
        suite_name = str(suite.get("name", ""))
        for case in (
            suite.get("testsuite", [])
            if isinstance(suite.get("testsuite"), list)
            else []
        ):
            if not isinstance(case, dict):
                continue
            name = f"{suite_name}.{case.get('name', '')}"
            names.append(name)
            if case.get("failures") or case.get("status") not in (None, "RUN", "OK"):
                failed.append(name)
            result = str(case.get("result", ""))
            if result == "SKIPPED" or case.get("skipped"):
                failed.append(name)
            if result == "DISABLED" or "DISABLED_" in str(case.get("name", "")):
                disabled.append(name)
    if counts["tests"] == 0:
        raise GateError(f"{label} matched zero tests")
    if counts["failures"] or counts["errors"] or failed:
        raise GateError(
            f"{label} reported failures/errors: failures={counts['failures']} "
            f"errors={counts['errors']} cases={sorted(set(failed))[:10]}"
        )
    if counts["disabled"] or disabled:
        raise GateError(
            f"{label} contains disabled tests: {sorted(set(disabled))[:10]}"
        )
    if required_prefix and any(not name.startswith(required_prefix) for name in names):
        raise GateError(
            f"{label} returned a test outside {required_prefix}: {names[:10]}"
        )
    if len(names) < counts["tests"]:
        # GoogleTest's JSON may omit parameterized expansions only if the output
        # itself is incomplete; require the enumerated cases to match the count.
        raise GateError(
            f"{label} JSON enumerated {len(names)} of {counts['tests']} tests"
        )
    return {
        "tests": counts["tests"],
        "failures": counts["failures"],
        "errors": counts["errors"],
        "disabled": counts["disabled"],
        "names": [name for name in names if name not in disabled],
    }


def clean_environment(seed, runtime):
    environment = {
        key: value for key, value in os.environ.items() if key not in SENSITIVE_ENV
    }
    for directory in (
        "home",
        "tmp",
        "xdg-config",
        "xdg-cache",
        "xdg-data",
        "xdg-state",
        "runtime",
    ):
        (runtime / directory).mkdir(parents=True, exist_ok=True)
    (runtime / "runtime").chmod(0o700)
    environment.update(
        HOME=str(runtime / "home"),
        TMPDIR=str(runtime / "tmp"),
        XDG_CONFIG_HOME=str(runtime / "xdg-config"),
        XDG_CACHE_HOME=str(runtime / "xdg-cache"),
        XDG_DATA_HOME=str(runtime / "xdg-data"),
        XDG_STATE_HOME=str(runtime / "xdg-state"),
        XDG_RUNTIME_DIR=str(runtime / "runtime"),
        TZ="UTC",
        LC_ALL="C",
        LANG="C",
        ASTERBOUND_REPLAY_SEED=str(seed),
        ASTERBOUND_BENCHMARK_SEED=str(seed),
    )
    return environment


def run_command(command, cwd, environment, log_path, timeout):
    with open(log_path, "wb") as log:
        process = subprocess.Popen(
            command,
            cwd=cwd,
            env=environment,
            stdout=log,
            stderr=subprocess.STDOUT,
            start_new_session=True,
        )
        try:
            returncode = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()
            raise GateError(f"command timed out after {timeout}s: {command[0]}")
    return returncode


def run_gate(game_tests, simulation_boundary, out_dir, seed=4807, timeout=600.0):
    game_filter = "SimulationDifferential.*"
    game_tests = Path(game_tests).resolve()
    simulation_boundary = Path(simulation_boundary).resolve()
    for label, path in (
        ("game_tests", game_tests),
        ("simulation_boundary_tests", simulation_boundary),
    ):
        if not path.is_file() or not os.access(path, os.X_OK):
            raise GateError(f"missing executable {label}: {path}")
    out = Path(out_dir).resolve()
    out.mkdir(parents=True, exist_ok=True)
    runtime = out / "runtime"
    if runtime.exists():
        shutil.rmtree(runtime)
    runtime.mkdir(parents=True)
    for directory in ("storage", "logs", "game", "boundary"):
        (runtime / directory).mkdir(parents=True, exist_ok=True)
    boot = {
        "storageDirectory": str(runtime / "storage"),
        "logDirectory": str(runtime / "logs"),
        "includeUGC": False,
    }
    (runtime / "sbinit.config").write_text(json.dumps(boot) + "\n", encoding="utf-8")
    environment = clean_environment(seed, runtime)
    report = {
        "schema_version": 1,
        "seed": seed,
        "game_filter": game_filter,
        "executables": {
            "game_tests": {"path": str(game_tests), "sha256": sha256_file(game_tests)},
            "simulation_boundary_tests": {
                "path": str(simulation_boundary),
                "sha256": sha256_file(simulation_boundary),
            },
        },
        "runs": [],
        "passed": False,
    }
    started = time.monotonic()
    try:
        game_json = runtime / "game-results.json"
        game_command = [
            str(game_tests),
            "-bootconfig",
            "sbinit.config",
            f"--gtest_filter={game_filter}",
            "--gtest_color=no",
            f"--gtest_output=json:{game_json}",
        ]
        game_log = out / "game-tests.log"
        game_code = run_command(game_command, runtime, environment, game_log, timeout)
        game_result = parse_gtest_report(
            game_json, "game_tests", "SimulationDifferential."
        )
        report["runs"].append(
            {
                "name": "game_tests",
                "command": game_command,
                "returncode": game_code,
                "log": str(game_log),
                "report": str(game_json),
                **game_result,
            }
        )
        if game_code != 0:
            raise GateError(f"game_tests exited with status {game_code}")

        boundary_json = runtime / "boundary-results.json"
        boundary_command = [
            str(simulation_boundary),
            "--gtest_color=no",
            f"--gtest_output=json:{boundary_json}",
        ]
        boundary_log = out / "simulation-boundary-tests.log"
        boundary_code = run_command(
            boundary_command, runtime / "boundary", environment, boundary_log, timeout
        )
        boundary_result = parse_gtest_report(boundary_json, "simulation_boundary_tests")
        report["runs"].append(
            {
                "name": "simulation_boundary_tests",
                "command": boundary_command,
                "returncode": boundary_code,
                "log": str(boundary_log),
                "report": str(boundary_json),
                **boundary_result,
            }
        )
        if boundary_code != 0:
            raise GateError(
                f"simulation_boundary_tests exited with status {boundary_code}"
            )
        report["passed"] = True
        report["reason"] = "determinism tests passed"
    except GateError as error:
        report["passed"] = False
        report["reason"] = str(error)
    except OSError as error:
        report["passed"] = False
        report["reason"] = f"cannot execute determinism test: {error}"
    report["elapsed_seconds"] = time.monotonic() - started
    report_path = out / "determinism-report.json"
    report_path.write_text(
        json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )
    print(
        f"Determinism gate: {'PASS' if report['passed'] else 'FAIL'} ({report['reason']})"
    )
    for run in report["runs"]:
        print(
            f"- {run['name']}: {run['tests']} tests, {run['failures']} failures, "
            f"{run['errors']} errors, {run['disabled']} disabled"
        )
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-tests", required=True)
    parser.add_argument("--simulation-boundary-tests", required=True)
    parser.add_argument("--out-dir", required=True)
    parser.add_argument("--seed", type=int, default=4807)
    parser.add_argument("--timeout", type=float, default=600.0)
    args = parser.parse_args(argv)
    try:
        report = run_gate(
            args.game_tests,
            args.simulation_boundary_tests,
            args.out_dir,
            args.seed,
            args.timeout,
        )
    except (GateError, OSError) as error:
        print(f"run-determinism-gate: {error}", file=sys.stderr)
        return 2
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
