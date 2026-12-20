#!/usr/bin/env python3
"""Run paired asset-free benchmarks and evaluate noise-resistant regressions.

The measured programs are built for the two revisions on the same runner. All
benchmark processes run interleaved on a fixed CPU set with a fixed workload,
seed, repetition count and warmup policy. Results are compared in paired log
ratio space using a cluster bootstrap over process pairs; one slow sample or
one noisy process pair therefore cannot fail a build.

The comparison history is carried in a workflow artifact. History is only
matched for entries with the same runner fingerprint and workload fingerprint,
and the artifact is read as untrusted JSON, never executed.
"""

import argparse
import hashlib
import html
import io
import json
import math
import os
import platform
import random
import statistics
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

SCHEMA_VERSION = 1
DEFAULT_WORKLOAD_ID = "asterbound-core-worker-v1"
DEFAULT_SEED = 4807
DEFAULT_PAIRS = 4
DEFAULT_REPETITIONS = 3
DEFAULT_MIN_TIME = "0.05s"
DEFAULT_MIN_WARMUP_TIME = "0.01"
DEFAULT_THRESHOLD = 0.05
DEFAULT_CONFIDENCE = 0.95
DEFAULT_BOOTSTRAP_SAMPLES = 2000
DEFAULT_BOOTSTRAP_SEED = 4807
MAX_HISTORY_BYTES = 4 * 1024 * 1024
MAX_ARTIFACT_BYTES = 16 * 1024 * 1024
MAX_HISTORY_ENTRIES = 30

# Keep this list deliberately fixed. A broad filter is still stable for
# benchmarks which exist in both revisions; rows present on only one side are
# reported separately and never gate the pair.
WORKLOADS = (
    {
        "binary": "core_benchmarks",
        "filter": (
            r"^(Clock/|Core/AStar/|Core/AssetPath/(split|join)/|"
            r"Core/Map/(HashMap|UnorderedMap)/Hit/|"
            r"Lua/(Utility/|Invoke/|Callback/|CallbackReturn/|DeclaredReturn/|"
            r"Context/|Coroutine/))"
        ),
    },
    {
        "binary": "worker_benchmarks",
        "filter": (
            r"^(simulation_batch|startup_batch|task_frame|worker_active_finish|"
            r"inline_construct_move|hot_invocation)"
        ),
    },
)
TIME_UNITS = {"ns": 1.0, "us": 1000.0, "ms": 1000000.0, "s": 1000000000.0}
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
}


class PerformanceError(ValueError):
    """A malformed workload, run or comparison configuration."""


def canonical_json(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True)


def sha256_text(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def finite_number(value, name, positive=False, nonnegative=False):
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise PerformanceError(f"{name} must be a finite number")
    number = float(value)
    if not math.isfinite(number):
        raise PerformanceError(f"{name} must be finite")
    if positive and number <= 0:
        raise PerformanceError(f"{name} must be positive")
    if nonnegative and number < 0:
        raise PerformanceError(f"{name} must be nonnegative")
    return number


def median(values):
    if not values:
        raise PerformanceError("median requires at least one value")
    return float(statistics.median(values))


def quantile(sorted_values, probability):
    """Linear interpolation quantile; empty input is an error."""
    if not sorted_values:
        raise PerformanceError("quantile requires at least one value")
    if probability <= 0:
        return float(sorted_values[0])
    if probability >= 1:
        return float(sorted_values[-1])
    position = (len(sorted_values) - 1) * probability
    lower = math.floor(position)
    upper = math.ceil(position)
    if lower == upper:
        return float(sorted_values[lower])
    fraction = position - lower
    return float(
        sorted_values[lower] * (1.0 - fraction) + sorted_values[upper] * fraction
    )


def mad(values):
    center = median(values)
    return median([abs(value - center) for value in values])


def bootstrap_median_ci(
    clusters,
    confidence=DEFAULT_CONFIDENCE,
    samples=DEFAULT_BOOTSTRAP_SAMPLES,
    seed=DEFAULT_BOOTSTRAP_SEED,
):
    """Cluster-bootstrap a median ratio in log space.

    Each cluster is one paired process invocation. Resampling clusters (rather
    than individual repetitions) keeps within-process correlation in the
    uncertainty estimate. The returned tuple is (point, low, high).
    """
    if not isinstance(clusters, list) or not clusters:
        raise PerformanceError("bootstrap requires nonempty clusters")
    if not 0.0 < confidence < 1.0:
        raise PerformanceError("confidence must be between zero and one")
    if not isinstance(samples, int) or samples < 1:
        raise PerformanceError("bootstrap samples must be a positive integer")
    normalized = []
    for cluster in clusters:
        if not isinstance(cluster, list) or not cluster:
            raise PerformanceError("bootstrap clusters must be nonempty lists")
        row = []
        for value in cluster:
            row.append(finite_number(value, "log ratio"))
        normalized.append(row)
    values = [item for cluster in normalized for item in cluster]
    point = median(values)
    rng = random.Random(seed)
    estimates = []
    count = len(normalized)
    for _ in range(samples):
        combined = []
        for _ in range(count):
            combined.extend(normalized[rng.randrange(count)])
        estimates.append(median(combined))
    estimates.sort()
    alpha = (1.0 - confidence) / 2.0
    low = quantile(estimates, alpha)
    high = quantile(estimates, 1.0 - alpha)
    return point, low, high


def benchmark_bootstrap_seed(seed, key):
    digest = hashlib.sha256(f"{seed}:{key}".encode()).digest()
    return int.from_bytes(digest[:8], "big")


def analyze_ratios(
    clusters,
    threshold=DEFAULT_THRESHOLD,
    confidence=DEFAULT_CONFIDENCE,
    samples=DEFAULT_BOOTSTRAP_SAMPLES,
    seed=DEFAULT_BOOTSTRAP_SEED,
):
    if not 0.0 < threshold < 1.0:
        raise PerformanceError("threshold must be between zero and one")
    point_log, low_log, high_log = bootstrap_median_ci(
        clusters, confidence, samples, seed
    )
    ratio = math.exp(point_log)
    ci_low = math.exp(low_log)
    ci_high = math.exp(high_log)
    regression_log = math.log1p(threshold)
    improvement_log = math.log1p(-threshold)
    pair_medians = [median(cluster) for cluster in clusters]
    required_worse = max(1, math.ceil(0.75 * len(clusters)))
    if (
        low_log > regression_log
        and point_log > regression_log
        and sum(1 for value in pair_medians if value > regression_log) >= required_worse
    ):
        status = "regression"
    elif high_log < improvement_log and point_log < improvement_log:
        status = "improvement"
    else:
        status = "within_noise"
    return {
        "ratio": ratio,
        "ci_low": ci_low,
        "ci_high": ci_high,
        "log_ratio": point_log,
        "log_ci_low": low_log,
        "log_ci_high": high_log,
        "log_mad": mad([value for cluster in clusters for value in cluster]),
        "pair_medians": pair_medians,
        "worse_pairs": sum(1 for value in pair_medians if value > regression_log),
        "status": status,
    }


def runner_fingerprint(metadata):
    payload = {
        "runner_os": str(metadata.get("runner_os", "")),
        "runner_arch": str(metadata.get("runner_arch", "")),
        "image_os": str(metadata.get("image_os", "")),
        "image_version": str(metadata.get("image_version", "")),
        "cpu_model": str(metadata.get("cpu_model", "")),
        "cpu_count": int(metadata.get("cpu_count", 0) or 0),
        "kernel": str(metadata.get("kernel", "")),
    }
    return sha256_text(canonical_json(payload))


def workload_config(
    workload_id=DEFAULT_WORKLOAD_ID,
    seed=DEFAULT_SEED,
    pairs=DEFAULT_PAIRS,
    repetitions=DEFAULT_REPETITIONS,
    min_time=DEFAULT_MIN_TIME,
    min_warmup_time=DEFAULT_MIN_WARMUP_TIME,
):
    if not isinstance(seed, int) or isinstance(seed, bool):
        raise PerformanceError("seed must be an integer")
    if not isinstance(pairs, int) or pairs < 2:
        raise PerformanceError("pairs must be an integer of at least 2")
    if not isinstance(repetitions, int) or repetitions < 1:
        raise PerformanceError("repetitions must be a positive integer")
    for label, value in (("min_time", min_time), ("min_warmup_time", min_warmup_time)):
        if not isinstance(value, str) or not value.strip():
            raise PerformanceError(f"{label} must be a nonempty string")
    config = {
        "id": str(workload_id),
        "seed": seed,
        "pairs": pairs,
        "repetitions": repetitions,
        "min_time": min_time,
        "min_warmup_time": min_warmup_time,
        "metric": "real_time",
        "workloads": [dict(item) for item in WORKLOADS],
    }
    config["fingerprint"] = sha256_text(canonical_json(config))
    return config


def validate_workload(workload):
    if not isinstance(workload, dict):
        raise PerformanceError("workload must be an object")
    expected = workload_config(
        workload.get("id"),
        workload.get("seed"),
        workload.get("pairs"),
        workload.get("repetitions"),
        workload.get("min_time"),
        workload.get("min_warmup_time"),
    )
    if workload.get("metric") != expected["metric"]:
        raise PerformanceError("workload metric must be real_time")
    if workload.get("workloads") != expected["workloads"]:
        raise PerformanceError("workload filters differ from the fixed CI workload")
    if workload.get("fingerprint") != expected["fingerprint"]:
        raise PerformanceError("workload fingerprint does not match its configuration")
    return expected


def collect_metadata(args):
    environment = os.environ
    cpus = []
    if hasattr(os, "sched_getaffinity"):
        try:
            cpus = sorted(os.sched_getaffinity(0))[:4]
        except OSError:
            cpus = []
    cpu_model = platform.processor() or platform.machine() or "unknown"
    try:
        for line in (
            Path("/proc/cpuinfo")
            .read_text(encoding="utf-8", errors="replace")
            .splitlines()
        ):
            if line.lower().startswith("model name"):
                value = line.split(":", 1)[1].strip() if ":" in line else ""
                if value:
                    cpu_model = value
                break
    except OSError:
        pass
    metadata = {
        "repository": environment.get("GITHUB_REPOSITORY", ""),
        "workflow": environment.get("GITHUB_WORKFLOW", ""),
        "run_id": environment.get("GITHUB_RUN_ID", ""),
        "run_attempt": environment.get("GITHUB_RUN_ATTEMPT", ""),
        "event": environment.get("GITHUB_EVENT_NAME", ""),
        "ref": environment.get("GITHUB_REF", ""),
        "base_ref": environment.get("GITHUB_BASE_REF", ""),
        "default_branch": environment.get("GITHUB_DEFAULT_BRANCH", "main"),
        "base_sha": str(args.base_sha),
        "head_sha": str(args.head_sha),
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "runner_os": environment.get("RUNNER_OS", platform.system()),
        "runner_arch": environment.get("RUNNER_ARCH", platform.machine()),
        "runner_name": environment.get("RUNNER_NAME", ""),
        "image_os": environment.get("ImageOS", ""),
        "image_version": environment.get("ImageVersion", ""),
        "cpu_model": cpu_model,
        "cpu_count": os.cpu_count() or 0,
        "affinity_cpus": cpus,
        "kernel": platform.release(),
    }
    metadata["runner_fingerprint"] = runner_fingerprint(metadata)
    return metadata


def child_environment(metadata, seed):
    environment = {
        key: value for key, value in os.environ.items() if key not in SENSITIVE_ENV
    }
    environment.update(
        ASTERBOUND_BENCHMARK_SEED=str(seed),
        ASTERBOUND_REPLAY_SEED=str(seed),
        TZ="UTC",
        LC_ALL="C",
        LANG="C",
    )
    return environment


def prepare_runtime(root, name, environment):
    runtime = Path(root) / name
    for directory in ("home", "tmp", "storage", "logs"):
        (runtime / directory).mkdir(parents=True, exist_ok=True)
    environment = dict(environment)
    environment.update(
        HOME=str(runtime / "home"),
        TMPDIR=str(runtime / "tmp"),
        XDG_CACHE_HOME=str(runtime / "home/.cache"),
        XDG_CONFIG_HOME=str(runtime / "home/.config"),
        XDG_DATA_HOME=str(runtime / "home/.local/share"),
        XDG_STATE_HOME=str(runtime / "home/.local/state"),
        XDG_RUNTIME_DIR=str(runtime / "runtime"),
    )
    (runtime / "runtime").mkdir(mode=0o700, exist_ok=True)
    return runtime, environment


def benchmark_command(binary, workload, output, revision, pair, seed):
    return [
        str(binary),
        f"--benchmark_filter={workload['filter']}",
        f"--benchmark_min_time={workload['min_time']}",
        f"--benchmark_min_warmup_time={workload['min_warmup_time']}",
        f"--benchmark_repetitions={workload['repetitions']}",
        "--benchmark_enable_random_interleaving=false",
        "--benchmark_report_aggregates_only=false",
        "--benchmark_color=false",
        f"--benchmark_out={output}",
        "--benchmark_out_format=json",
        (
            f"--benchmark_context=seed={seed},workload={workload['id']},"
            f"revision={revision},pair={pair}"
        ),
    ]


def parse_invocation(path, binary, context_expected):
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise PerformanceError(f"cannot read benchmark output {path}: {error}")
    if not isinstance(data, dict) or not isinstance(data.get("benchmarks"), list):
        raise PerformanceError(f"benchmark output lacks benchmarks: {path}")
    context = data.get("context")
    if not isinstance(context, dict):
        raise PerformanceError(f"benchmark output lacks context: {path}")
    for key, expected in context_expected.items():
        if str(context.get(key)) != str(expected):
            raise PerformanceError(
                f"benchmark context {key} mismatch: {context.get(key)!r} != {expected!r}"
            )
    iterations = []
    errors = []
    for row in data["benchmarks"]:
        if not isinstance(row, dict):
            raise PerformanceError(f"malformed benchmark row in {path}")
        if row.get("error_occurred") or row.get("error_message"):
            errors.append(str(row.get("name", "<unknown>")))
            continue
        if row.get("run_type") != "iteration":
            continue
        name = row.get("name")
        if not isinstance(name, str) or not name or len(name) > 300:
            raise PerformanceError(f"invalid benchmark name in {path}")
        unit = row.get("time_unit")
        if unit not in TIME_UNITS:
            raise PerformanceError(f"invalid time unit {unit!r} for {name}")
        try:
            repetitions = int(row["repetitions"])
            index = int(row["repetition_index"])
            threads = int(row["threads"])
        except (KeyError, TypeError, ValueError):
            raise PerformanceError(f"invalid repetition metadata for {name}")
        if repetitions < 1 or not 0 <= index < repetitions or threads < 1:
            raise PerformanceError(f"invalid repetition index for {name}")
        real = finite_number(row.get("real_time"), f"{name} real_time", positive=True)
        cpu = finite_number(row.get("cpu_time"), f"{name} cpu_time", positive=True)
        iterations.append(
            {
                "name": name,
                "real_time": real,
                "cpu_time": cpu,
                "time_unit": unit,
                "threads": threads,
                "repetitions": repetitions,
                "repetition_index": index,
            }
        )
    if errors:
        raise PerformanceError(f"benchmark reported errors for {binary}: {errors[:5]}")
    if not iterations:
        raise PerformanceError(f"benchmark filter matched no iterations in {path}")
    return context, iterations


def run_pairs(args):
    out = Path(args.out).resolve()
    raw = out / "raw"
    raw.mkdir(parents=True, exist_ok=True)
    workload = workload_config(
        args.workload_id,
        args.seed,
        args.pairs,
        args.repetitions,
        args.min_time,
        args.min_warmup_time,
    )
    metadata = collect_metadata(args)
    base_dir = Path(args.base_bin).resolve()
    head_dir = Path(args.head_bin).resolve()
    binaries = {"base": base_dir, "head": head_dir}
    for revision, directory in binaries.items():
        if not directory.is_dir():
            raise PerformanceError(f"missing {revision} binary directory: {directory}")
        for item in workload["workloads"]:
            path = directory / item["binary"]
            if not path.is_file():
                raise PerformanceError(f"missing {revision} binary: {path}")
            if not os.access(path, os.X_OK):
                raise PerformanceError(f"{revision} binary is not executable: {path}")

    environment = child_environment(metadata, workload["seed"])
    runtime_root = raw / "runtime"
    runs = []
    all_cpus = None
    if hasattr(os, "sched_setaffinity"):
        try:
            all_cpus = sorted(os.sched_getaffinity(0))[:4]
        except OSError:
            all_cpus = None

    def pin_child():
        if all_cpus:
            try:
                os.sched_setaffinity(0, set(all_cpus))
            except OSError:
                pass

    for pair in range(workload["pairs"]):
        order = "AB" if pair % 2 == 0 else "BA"
        for label in order:
            revision = "base" if label == "A" else "head"
            for item in workload["workloads"]:
                binary_name = item["binary"]
                binary = binaries[revision] / binary_name
                stem = f"pair{pair}-{revision}-{binary_name}"
                json_path = raw / f"{stem}.json"
                log_path = raw / f"{stem}.log"
                runtime, env = prepare_runtime(runtime_root, stem, environment)
                command = benchmark_command(
                    binary,
                    {
                        **item,
                        **{
                            k: workload[k]
                            for k in (
                                "min_time",
                                "min_warmup_time",
                                "repetitions",
                                "id",
                            )
                        },
                    },
                    json_path,
                    revision,
                    pair,
                    workload["seed"],
                )
                with open(log_path, "wb") as log:
                    try:
                        result = subprocess.run(
                            command,
                            check=False,
                            cwd=runtime,
                            env=env,
                            stdout=log,
                            stderr=subprocess.STDOUT,
                            timeout=args.timeout_seconds,
                            preexec_fn=pin_child if all_cpus else None,
                        )
                    except subprocess.TimeoutExpired:
                        raise PerformanceError(
                            f"benchmark timed out after {args.timeout_seconds}s: {stem}"
                        )
                if result.returncode != 0:
                    detail = ""
                    try:
                        detail = log_path.read_text(encoding="utf-8", errors="replace")[
                            -1000:
                        ]
                    except OSError:
                        pass
                    raise PerformanceError(
                        f"benchmark failed ({result.returncode}) for {stem}: {detail.strip()}"
                    )
                context, iterations = parse_invocation(
                    json_path,
                    binary_name,
                    {
                        "seed": workload["seed"],
                        "workload": workload["id"],
                        "revision": revision,
                        "pair": pair,
                    },
                )
                if str(context.get("seed")) != str(workload["seed"]):
                    raise PerformanceError(f"seed context mismatch in {stem}")
                runs.append(
                    {
                        "pair": pair,
                        "order": order,
                        "revision": revision,
                        "sha": metadata["base_sha"]
                        if revision == "base"
                        else metadata["head_sha"],
                        "workload_id": workload["id"],
                        "seed": workload["seed"],
                        "binary": binary_name,
                        "filter": item["filter"],
                        "context": {
                            k: context.get(k)
                            for k in ("seed", "workload", "revision", "pair")
                        },
                        "runner_fingerprint": metadata["runner_fingerprint"],
                        "iterations": iterations,
                        "raw_file": str(json_path.relative_to(out)),
                        "log_file": str(log_path.relative_to(out)),
                    }
                )

    manifest = {
        "schema_version": SCHEMA_VERSION,
        "metadata": metadata,
        "workload": workload,
        "runs": runs,
    }
    manifest_path = out / "manifest.json"
    manifest_path.write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )
    return manifest_path


def validate_metadata(metadata):
    if not isinstance(metadata, dict):
        raise PerformanceError("metadata must be an object")
    if metadata.get("runner_fingerprint") != runner_fingerprint(metadata):
        raise PerformanceError("runner fingerprint does not match runner metadata")
    for key in ("base_sha", "head_sha"):
        if not isinstance(metadata.get(key), str) or not metadata[key]:
            raise PerformanceError(f"metadata missing {key}")


def parse_run_iterations(run, workload, metadata):
    if run.get("workload_id") != workload["id"]:
        raise PerformanceError("run workload ID does not match manifest workload")
    if run.get("seed") != workload["seed"]:
        raise PerformanceError("run seed does not match manifest workload")
    if run.get("binary") not in {item["binary"] for item in workload["workloads"]}:
        raise PerformanceError(f"unexpected benchmark binary {run.get('binary')!r}")
    context = run.get("context")
    if not isinstance(context, dict):
        raise PerformanceError("run lacks benchmark context")
    for key, expected in (
        ("seed", workload["seed"]),
        ("workload", workload["id"]),
        ("revision", run.get("revision")),
        ("pair", run.get("pair")),
    ):
        if str(context.get(key)) != str(expected):
            raise PerformanceError(f"run context {key} mismatch")
    iterations = run.get("iterations")
    if not isinstance(iterations, list) or not iterations:
        raise PerformanceError("run lacks benchmark iterations")
    grouped = {}
    for row in iterations:
        if not isinstance(row, dict):
            raise PerformanceError("malformed benchmark iteration")
        if row.get("error_occurred") or row.get("error_message"):
            raise PerformanceError("benchmark run contains an error")
        name = row.get("name")
        if not isinstance(name, str) or not name or len(name) > 300:
            raise PerformanceError("invalid benchmark name")
        unit = row.get("time_unit")
        if unit not in TIME_UNITS:
            raise PerformanceError(f"invalid time unit for {name}")
        repetitions = int(row.get("repetitions", 0))
        index = int(row.get("repetition_index", -1))
        threads = int(row.get("threads", 0))
        if repetitions != workload["repetitions"]:
            raise PerformanceError(
                f"{name} repetitions {repetitions} != {workload['repetitions']}"
            )
        if index < 0 or index >= repetitions or threads < 1:
            raise PerformanceError(f"{name} has invalid repetition metadata")
        real = finite_number(row.get("real_time"), f"{name} real_time", positive=True)
        cpu = finite_number(row.get("cpu_time"), f"{name} cpu_time", positive=True)
        bucket = grouped.setdefault(
            name,
            {"unit": unit, "threads": threads, "repetitions": repetitions, "rows": {}},
        )
        if (
            bucket["unit"] != unit
            or bucket["threads"] != threads
            or bucket["repetitions"] != repetitions
        ):
            raise PerformanceError(f"{name} changed metadata within a run")
        if index in bucket["rows"]:
            raise PerformanceError(f"duplicate repetition {index} for {name}")
        bucket["rows"][index] = {"real_time": real, "cpu_time": cpu}
    for name, bucket in grouped.items():
        if sorted(bucket["rows"]) != list(range(workload["repetitions"])):
            raise PerformanceError(f"{name} is missing benchmark repetitions")
    return grouped


def validate_history_shape(history):
    if not isinstance(history, dict) or history.get("schema_version") != SCHEMA_VERSION:
        raise PerformanceError("unsupported performance history schema")
    entries = history.get("entries")
    if not isinstance(entries, list):
        raise PerformanceError("performance history entries must be a list")
    clean = []
    for entry in entries:
        if not isinstance(entry, dict):
            continue
        if not isinstance(entry.get("run_id"), (str, int)) or not isinstance(
            entry.get("run_attempt"), (str, int)
        ):
            continue
        if not isinstance(entry.get("runner_fingerprint"), str) or not isinstance(
            entry.get("workload_fingerprint"), str
        ):
            continue
        if not isinstance(entry.get("benchmarks"), dict):
            continue
        clean.append(entry)
    return {"schema_version": SCHEMA_VERSION, "entries": clean}


def history_trend(history, report):
    section = {
        "available": False,
        "matched_entries": [],
        "trend": {},
        "previous": None,
        "notes": [],
    }
    if history is None:
        section["notes"].append("No performance history artifact was supplied")
        return section
    try:
        clean = validate_history_shape(history)
    except PerformanceError as error:
        section["notes"].append(f"Performance history ignored: {error}")
        return section
    matched = []
    mismatched = 0
    for entry in clean["entries"]:
        if (
            entry.get("runner_fingerprint") == report["runner_fingerprint"]
            and entry.get("workload_fingerprint") == report["workload_fingerprint"]
        ):
            matched.append(entry)
        else:
            mismatched += 1
    if mismatched:
        section["notes"].append(
            f"{mismatched} history entries ignored: runner image/CPU or workload fingerprint differs"
        )
    current_run = str(report["metadata"].get("run_id", ""))
    current_attempt = str(report["metadata"].get("run_attempt", ""))
    matched = [
        entry
        for entry in matched
        if not (
            str(entry.get("run_id")) == current_run
            and str(entry.get("run_attempt")) == current_attempt
        )
    ]
    matched.sort(
        key=lambda entry: (
            str(entry.get("timestamp", "")),
            str(entry.get("run_id", "")),
            str(entry.get("run_attempt", "")),
        )
    )
    if not matched:
        section["notes"].append("No matching prior runner/workload history entries")
        return section
    section["available"] = True
    previous = matched[-1]
    section["previous"] = {
        "run_id": previous.get("run_id"),
        "run_attempt": previous.get("run_attempt"),
        "head_sha": previous.get("head_sha", ""),
        "timestamp": previous.get("timestamp", ""),
        "gate_passed": previous.get("gate_passed"),
    }
    section["matched_entries"] = [
        {
            "run_id": entry.get("run_id"),
            "run_attempt": entry.get("run_attempt"),
            "head_sha": entry.get("head_sha", ""),
            "timestamp": entry.get("timestamp", ""),
            "gate_passed": entry.get("gate_passed"),
            "regressions": entry.get("regressions", []),
        }
        for entry in matched[-5:]
    ]
    previous_benchmarks = previous.get("benchmarks", {})
    trend = {}
    for key, current in report["benchmarks"].items():
        old = previous_benchmarks.get(key)
        if not isinstance(old, dict):
            continue
        old_median = old.get("median_ns")
        new_median = current.get("head_median_ns")
        if (
            isinstance(old_median, (int, float))
            and not isinstance(old_median, bool)
            and math.isfinite(old_median)
            and old_median > 0
            and isinstance(new_median, (int, float))
            and math.isfinite(new_median)
        ):
            trend[key] = (new_median / old_median - 1.0) * 100.0
    section["trend"] = trend
    return section


def compare_manifest(
    manifest,
    history=None,
    threshold=DEFAULT_THRESHOLD,
    confidence=DEFAULT_CONFIDENCE,
    bootstrap_samples=DEFAULT_BOOTSTRAP_SAMPLES,
    bootstrap_seed=DEFAULT_BOOTSTRAP_SEED,
):
    if (
        not isinstance(manifest, dict)
        or manifest.get("schema_version") != SCHEMA_VERSION
    ):
        raise PerformanceError("unsupported performance manifest schema")
    if not 0.0 < threshold < 1.0:
        raise PerformanceError("threshold must be between zero and one")
    metadata = manifest.get("metadata")
    validate_metadata(metadata)
    workload = validate_workload(manifest.get("workload"))
    runs = manifest.get("runs")
    if not isinstance(runs, list) or not runs:
        raise PerformanceError("manifest contains no paired runs")
    expected_binaries = [item["binary"] for item in workload["workloads"]]
    if len(set(expected_binaries)) != len(expected_binaries):
        raise PerformanceError("duplicate benchmark binary in workload")
    indexed = {}
    seen_pairs = set()
    pair_revision_order = {}
    for position, run in enumerate(runs):
        if not isinstance(run, dict):
            raise PerformanceError("malformed run entry")
        revision = run.get("revision")
        if revision not in ("base", "head"):
            raise PerformanceError("run revision must be base or head")
        pair = run.get("pair")
        if (
            not isinstance(pair, int)
            or isinstance(pair, bool)
            or not 0 <= pair < workload["pairs"]
        ):
            raise PerformanceError("run pair index is out of range")
        expected_order = "AB" if pair % 2 == 0 else "BA"
        if run.get("order") != expected_order:
            raise PerformanceError(f"pair {pair} order must be {expected_order}")
        expected_revisions = (
            ["base", "head"] if expected_order == "AB" else ["head", "base"]
        )
        order_so_far = pair_revision_order.setdefault(pair, [])
        if not order_so_far or order_so_far[-1] != revision:
            if revision in order_so_far or len(order_so_far) >= len(expected_revisions):
                raise PerformanceError(f"pair {pair} revision does not match its order")
            if revision != expected_revisions[len(order_so_far)]:
                raise PerformanceError(f"pair {pair} revision does not match its order")
            order_so_far.append(revision)
        expected_sha = (
            metadata["base_sha"] if revision == "base" else metadata["head_sha"]
        )
        if run.get("sha") != expected_sha:
            raise PerformanceError(f"run sha does not match metadata for {revision}")
        if run.get("runner_fingerprint") not in (None, metadata["runner_fingerprint"]):
            raise PerformanceError(
                "runs were not collected on the same runner fingerprint"
            )
        binary = run.get("binary")
        if binary not in expected_binaries:
            raise PerformanceError(f"unexpected binary {binary!r}")
        key = (pair, revision, binary)
        if key in indexed:
            raise PerformanceError(f"duplicate run for pair {pair} {revision} {binary}")
        grouped = parse_run_iterations(run, workload, metadata)
        indexed[key] = grouped
        seen_pairs.add(pair)
        # Runs arrive in pair order; each pair visits the scheduled revisions in
        # order, with all workload binaries for one revision adjacent.
        if position > 0:
            previous = runs[position - 1]
            if pair < previous.get("pair", -1):
                raise PerformanceError("runs are not in pair order")
    if len(seen_pairs) != workload["pairs"]:
        raise PerformanceError("manifest does not contain every configured pair")
    for pair in range(workload["pairs"]):
        for revision in ("base", "head"):
            for binary in expected_binaries:
                if (pair, revision, binary) not in indexed:
                    raise PerformanceError(
                        f"missing run for pair {pair} {revision} {binary}"
                    )

    benchmarks = {}
    unmatched = {}
    regressions = []
    improvements = []
    for binary in expected_binaries:
        base_names = set(indexed[(0, "base", binary)])
        head_names = set(indexed[(0, "head", binary)])
        for pair in range(workload["pairs"]):
            if set(indexed[(pair, "base", binary)]) != base_names:
                raise PerformanceError(
                    f"{binary} base benchmark set changed in pair {pair}"
                )
            if set(indexed[(pair, "head", binary)]) != head_names:
                raise PerformanceError(
                    f"{binary} head benchmark set changed in pair {pair}"
                )
        common = sorted(base_names & head_names)
        unmatched[binary] = {
            "base_only": sorted(base_names - head_names),
            "head_only": sorted(head_names - base_names),
        }
        if not common:
            raise PerformanceError(
                f"{binary} has no benchmarks common to both revisions"
            )
        for name in common:
            base_meta = indexed[(0, "base", binary)][name]
            head_meta = indexed[(0, "head", binary)][name]
            if base_meta["unit"] != head_meta["unit"]:
                raise PerformanceError(
                    f"{binary}::{name} time unit differs between revisions"
                )
            if base_meta["threads"] != head_meta["threads"]:
                raise PerformanceError(
                    f"{binary}::{name} thread count differs between revisions"
                )
            unit = base_meta["unit"]
            factor = TIME_UNITS[unit]
            clusters = []
            base_ns_samples = []
            head_ns_samples = []
            base_medians = []
            head_medians = []
            for pair in range(workload["pairs"]):
                base_rows = indexed[(pair, "base", binary)][name]["rows"]
                head_rows = indexed[(pair, "head", binary)][name]["rows"]
                indices = sorted(base_rows)
                if indices != sorted(head_rows):
                    raise PerformanceError(
                        f"{binary}::{name} repetition indices differ"
                    )
                pair_logs = []
                pair_base = []
                pair_head = []
                for index in indices:
                    base_value = base_rows[index]["real_time"]
                    head_value = head_rows[index]["real_time"]
                    pair_logs.append(math.log(head_value / base_value))
                    pair_base.append(base_value * factor)
                    pair_head.append(head_value * factor)
                clusters.append(pair_logs)
                base_ns_samples.extend(pair_base)
                head_ns_samples.extend(pair_head)
                base_medians.append(median(pair_base))
                head_medians.append(median(pair_head))
            stats = analyze_ratios(
                clusters,
                threshold,
                confidence,
                bootstrap_samples,
                benchmark_bootstrap_seed(bootstrap_seed, f"{binary}::{name}"),
            )
            key = f"{binary}::{name}"
            entry = {
                "binary": binary,
                "name": name,
                "unit": unit,
                "threads": base_meta["threads"],
                "base_median_ns": median(base_ns_samples),
                "head_median_ns": median(head_ns_samples),
                "base_median_unit": median(
                    [value / factor for value in base_ns_samples]
                ),
                "head_median_unit": median(
                    [value / factor for value in head_ns_samples]
                ),
                "base_samples": len(base_ns_samples),
                "head_samples": len(head_ns_samples),
                "base_pair_medians_ns": base_medians,
                "head_pair_medians_ns": head_medians,
                **stats,
            }
            benchmarks[key] = entry
            if entry["status"] == "regression":
                regressions.append(key)
            elif entry["status"] == "improvement":
                improvements.append(key)
    regressions.sort()
    improvements.sort()
    report = {
        "schema_version": SCHEMA_VERSION,
        "metadata": metadata,
        "workload": workload,
        "runner_fingerprint": metadata["runner_fingerprint"],
        "workload_fingerprint": workload["fingerprint"],
        "settings": {
            "threshold": threshold,
            "confidence": confidence,
            "bootstrap_samples": bootstrap_samples,
            "bootstrap_seed": bootstrap_seed,
            "metric": "real_time",
        },
        "benchmarks": benchmarks,
        "unmatched": unmatched,
        "regressions": regressions,
        "improvements": improvements,
        "gate": {
            "passed": not regressions,
            "exit_code": 0 if not regressions else 1,
            "reason": "no confirmed regressions"
            if not regressions
            else f"{len(regressions)} confirmed regression(s)",
        },
    }
    report["history"] = history_trend(history, report)
    return report


def md_escape(value):
    text = str(value).replace("\r\n", "\n").replace("\r", "\n")
    return "".join(
        html.escape(char, quote=True)
        if char.isalnum() or char in " "
        else f"&#{ord(char)};"
        for char in text
    )


def format_ns(value):
    if (
        not isinstance(value, (int, float))
        or isinstance(value, bool)
        or not math.isfinite(value)
    ):
        return "unavailable"
    for unit, scale in (("s", 1e9), ("ms", 1e6), ("us", 1e3), ("ns", 1.0)):
        if value >= scale or unit == "ns":
            return f"{value / scale:.3f} {unit}"
    return f"{value:,.3f} ns"


def format_ratio(value):
    return f"{value:.3f}x"


def render_markdown(report):
    metadata = report["metadata"]
    workload = report["workload"]
    gate = report["gate"]
    lines = [
        f"## Performance regression: {'PASS' if gate['passed'] else 'FAIL'}",
        "",
        f"- Base revision: `{md_escape(metadata.get('base_sha', ''))}`",
        f"- Candidate revision: `{md_escape(metadata.get('head_sha', ''))}`",
        (
            f"- Runner: {md_escape(metadata.get('runner_os', 'unknown'))}/{md_escape(metadata.get('runner_arch', 'unknown'))}, "
            f"image {md_escape(metadata.get('image_os', 'unknown'))} {md_escape(metadata.get('image_version', 'unknown'))}, "
            f"CPU {md_escape(metadata.get('cpu_model', 'unknown'))} x {metadata.get('cpu_count', 0)}"
        ),
        f"- Runner fingerprint: `{md_escape(report['runner_fingerprint'])}`",
        (
            f"- Workload: `{md_escape(workload['id'])}`, seed `{workload['seed']}`, "
            f"pairs `{workload['pairs']}`, repetitions `{workload['repetitions']}`, "
            f"metric `{report['settings']['metric']}`, min_time `{md_escape(workload['min_time'])}`"
        ),
        (
            f"- Gate: {'PASS' if gate['passed'] else 'FAIL'} ({md_escape(gate['reason'])}); "
            f"threshold {report['settings']['threshold']:.1%}, confidence {report['settings']['confidence']:.1%}, "
            f"cluster-bootstrap samples {report['settings']['bootstrap_samples']}"
        ),
        "",
    ]
    if report["regressions"]:
        lines += [
            "### Confirmed regressions",
            "",
            "| Benchmark | Base | Head | Ratio | CI low | CI high | Pairs worse | Samples |",
            "| --- | --- | --- | --- | --- | --- | --- | --- |",
        ]
        for key in report["regressions"]:
            item = report["benchmarks"][key]
            lines.append(
                f"| {md_escape(key)} | {format_ns(item['base_median_ns'])} | "
                f"{format_ns(item['head_median_ns'])} | {format_ratio(item['ratio'])} | "
                f"{format_ratio(item['ci_low'])} | {format_ratio(item['ci_high'])} | "
                f"{item['worse_pairs']}/{workload['pairs']} | {item['base_samples']}+{item['head_samples']} |"
            )
        lines.append("")
    lines += [
        "### Benchmarks",
        "",
        "| Benchmark | Base | Head | Head/Base | CI low | CI high | Status | Samples |",
        "| --- | --- | --- | --- | --- | --- | --- | --- |",
    ]
    for key in sorted(report["benchmarks"]):
        item = report["benchmarks"][key]
        lines.append(
            f"| {md_escape(key)} | {format_ns(item['base_median_ns'])} | "
            f"{format_ns(item['head_median_ns'])} | {format_ratio(item['ratio'])} | "
            f"{format_ratio(item['ci_low'])} | {format_ratio(item['ci_high'])} | "
            f"{md_escape(item['status'])} | {item['base_samples']}+{item['head_samples']} |"
        )
    unmatched = report.get("unmatched", {})
    unmatched_lines = []
    for binary, values in sorted(unmatched.items()):
        if values.get("base_only"):
            unmatched_lines.append(
                f"- {md_escape(binary)} base-only: {md_escape(', '.join(values['base_only'][:20]))}"
            )
        if values.get("head_only"):
            unmatched_lines.append(
                f"- {md_escape(binary)} head-only: {md_escape(', '.join(values['head_only'][:20]))}"
            )
    lines += [
        "",
        "Rows present on only one revision are excluded from the gate; they are listed here for workload review.",
    ]
    lines += unmatched_lines or ["- None"]
    history = report.get("history", {})
    lines += ["", "### History (artifacts)", ""]
    if history.get("available"):
        previous = history.get("previous") or {}
        lines += [
            (
                f"Previous matching run: `{md_escape(previous.get('run_id', ''))}` "
                f"(attempt {md_escape(previous.get('run_attempt', ''))}, "
                f"`{md_escape(previous.get('head_sha', ''))}`, {md_escape(previous.get('timestamp', ''))})"
            ),
            "",
            "| Run | Attempt | Head | Time | Gate | Regressions |",
            "| --- | --- | --- | --- | --- | --- |",
        ]
        for entry in history.get("matched_entries", []):
            lines.append(
                f"| {md_escape(entry.get('run_id', ''))} | {md_escape(entry.get('run_attempt', ''))} | "
                f"{md_escape(entry.get('head_sha', ''))} | {md_escape(entry.get('timestamp', ''))} | "
                f"{md_escape(entry.get('gate_passed', ''))} | "
                f"{md_escape(len(entry.get('regressions', [])))} |"
            )
        trend = history.get("trend", {})
        if trend:
            lines += [
                "",
                "Change in candidate median versus previous matching run (percent):",
                "",
                "| Benchmark | Delta |",
                "| --- | --- |",
            ]
            for key in sorted(trend):
                lines.append(f"| {md_escape(key)} | {trend[key]:+.2f}% |")
    else:
        lines.append("- unavailable")
    for note in history.get("notes", []):
        lines.append(f"- {md_escape(note)}")
    lines.append("")
    return "\n".join(lines)


def write_report(report, out_dir):
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    (out / "report.json").write_text(
        json.dumps(report, indent=2, sort_keys=True, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    summary = render_markdown(report)
    (out / "summary.md").write_text(summary + "\n", encoding="utf-8")
    return summary


def summarize_report_for_history(report):
    metadata = report["metadata"]
    benchmarks = {}
    for key in sorted(report["benchmarks"]):
        item = report["benchmarks"][key]
        benchmarks[key] = {
            "median_ns": item["head_median_ns"],
            "base_median_ns": item["base_median_ns"],
            "ratio": item["ratio"],
            "status": item["status"],
        }
    entry = {
        "run_id": str(metadata.get("run_id", "")),
        "run_attempt": str(metadata.get("run_attempt", "")),
        "timestamp": str(metadata.get("timestamp", "")),
        "event": str(metadata.get("event", "")),
        "ref": str(metadata.get("ref", "")),
        "head_sha": str(metadata.get("head_sha", "")),
        "base_sha": str(metadata.get("base_sha", "")),
        "runner_fingerprint": report["runner_fingerprint"],
        "workload_id": report["workload"]["id"],
        "workload_fingerprint": report["workload_fingerprint"],
        "seed": report["workload"]["seed"],
        "gate_passed": bool(report["gate"]["passed"]),
        "regressions": list(report["regressions"]),
        "benchmarks": benchmarks,
    }
    return entry


def merge_history(history, report, max_entries=MAX_HISTORY_ENTRIES):
    if not isinstance(max_entries, int) or max_entries < 1:
        raise PerformanceError("max_entries must be a positive integer")
    try:
        clean = (
            validate_history_shape(history)
            if history is not None
            else {"schema_version": SCHEMA_VERSION, "entries": []}
        )
    except PerformanceError:
        clean = {"schema_version": SCHEMA_VERSION, "entries": []}
    entry = summarize_report_for_history(report=report)
    identity = (entry["run_id"], entry["run_attempt"])
    kept = [
        item
        for item in clean["entries"]
        if (str(item.get("run_id")), str(item.get("run_attempt"))) != identity
    ]
    kept.append(entry)
    kept.sort(
        key=lambda item: (
            str(item.get("timestamp", "")),
            str(item.get("run_id", "")),
            str(item.get("run_attempt", "")),
        )
    )
    return {"schema_version": SCHEMA_VERSION, "entries": kept[-max_entries:]}


def parse_history_file(path):
    if not path:
        return None
    try:
        raw = Path(path).read_text(encoding="utf-8")
        if len(raw.encode("utf-8")) > MAX_HISTORY_BYTES:
            raise PerformanceError("performance history is too large")
        return json.loads(raw)
    except PerformanceError:
        raise
    except (OSError, ValueError) as error:
        raise PerformanceError(f"cannot read performance history {path}: {error}")


def trusted_workflow_run(run, repository, branch, workflow):
    return (
        isinstance(run, dict)
        and run.get("event") in ("push", "workflow_dispatch")
        and run.get("status") == "completed"
        and run.get("conclusion") == "success"
        and run.get("head_branch") == branch
        and isinstance(run.get("head_repository"), dict)
        and run["head_repository"].get("full_name") == repository
        and isinstance(run.get("repository"), dict)
        and run["repository"].get("full_name") == repository
        and run.get("path") in (f".github/workflows/{workflow}", workflow)
        and isinstance(run.get("id"), (int, str))
    )


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def http_bytes(url, token, api_origin, max_bytes, timeout=30):
    """Fetch a URL, following redirects without leaking Authorization cross-origin."""
    current = url
    for _ in range(6):
        parsed = urllib.parse.urlsplit(current)
        if parsed.scheme not in ("https", "http") or not parsed.hostname:
            raise PerformanceError("unsupported URL in GitHub API response")
        if parsed.scheme != "https" and parsed.hostname not in (
            "127.0.0.1",
            "localhost",
            "::1",
        ):
            raise PerformanceError("GitHub API URL must use HTTPS")
        current_origin = (parsed.scheme, parsed.netloc)
        headers = {
            "Accept": "application/vnd.github+json",
            "X-GitHub-Api-Version": "2022-11-28",
            "User-Agent": "asterbound-performance-ci",
        }
        if token and current_origin == api_origin:
            headers["Authorization"] = f"Bearer {token}"
        request = urllib.request.Request(current, headers=headers)
        opener = urllib.request.build_opener(NoRedirect)
        try:
            with opener.open(request, timeout=timeout) as response:
                data = response.read(max_bytes + 1)
                if len(data) > max_bytes:
                    raise PerformanceError("artifact exceeds download size limit")
                return data
        except urllib.error.HTTPError as error:
            try:
                if error.code in (301, 302, 303, 307, 308) and error.headers.get(
                    "Location"
                ):
                    current = urllib.parse.urljoin(current, error.headers["Location"])
                    continue
                raise PerformanceError(f"GitHub API request failed ({error.code})")
            finally:
                error.close()
    raise PerformanceError("too many GitHub API redirects")


def history_json_from_artifact(data):
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            total = sum(
                info.file_size for info in archive.infolist() if not info.is_dir()
            )
            if total > MAX_HISTORY_BYTES:
                raise PerformanceError("history artifact expands beyond size limit")
            for info in archive.infolist():
                name = info.filename.replace("\\", "/")
                if info.is_dir() or name.startswith("/") or ".." in name.split("/"):
                    continue
                if name.rsplit("/", 1)[-1] != "history.json":
                    continue
                with archive.open(info) as source:
                    raw = source.read(MAX_HISTORY_BYTES + 1)
                if len(raw) > MAX_HISTORY_BYTES:
                    raise PerformanceError("history.json exceeds size limit")
                parsed = json.loads(raw.decode("utf-8"))
                return validate_history_shape(parsed)
    except (zipfile.BadZipFile, UnicodeDecodeError, ValueError) as error:
        raise PerformanceError(f"invalid history artifact: {error}")
    raise PerformanceError("history artifact has no history.json")


def fetch_history(api_url, repository, token, branch, workflow, artifact_name):
    api_url = api_url.rstrip("/")
    parsed = urllib.parse.urlsplit(api_url)
    origin = (parsed.scheme, parsed.netloc)

    def get_json(path):
        data = http_bytes(api_url + path, token, origin, MAX_ARTIFACT_BYTES)
        try:
            return json.loads(data.decode("utf-8"))
        except (UnicodeDecodeError, ValueError) as error:
            raise PerformanceError(f"invalid GitHub API JSON: {error}")

    workflow_path = urllib.parse.quote(workflow, safe="")
    runs = get_json(
        f"/repos/{repository}/actions/workflows/{workflow_path}/runs"
        f"?branch={urllib.parse.quote(branch, safe='')}&status=completed&per_page=30"
    )
    candidates = []
    if isinstance(runs, dict) and isinstance(runs.get("workflow_runs"), list):
        for run in runs["workflow_runs"]:
            if trusted_workflow_run(run, repository, branch, workflow):
                candidates.append(run)
    candidates.sort(
        key=lambda run: (str(run.get("created_at", "")), str(run.get("id", ""))),
        reverse=True,
    )
    for run in candidates[:10]:
        artifacts = get_json(
            f"/repos/{repository}/actions/runs/{run['id']}/artifacts?per_page=100"
        )
        items = artifacts.get("artifacts", []) if isinstance(artifacts, dict) else []
        matching = [
            item
            for item in items
            if isinstance(item, dict)
            and item.get("name") == artifact_name
            and not item.get("expired", False)
        ]
        if not matching:
            continue
        artifact = max(matching, key=lambda item: str(item.get("created_at", "")))
        artifact_id = artifact.get("id")
        if not isinstance(artifact_id, int):
            continue
        data = http_bytes(
            f"{api_url}/repos/{repository}/actions/artifacts/{artifact_id}/zip",
            token,
            origin,
            MAX_ARTIFACT_BYTES,
        )
        return history_json_from_artifact(data)
    return {"schema_version": SCHEMA_VERSION, "entries": []}


def history_fetch_command(args):
    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    repository = os.environ.get("GITHUB_REPOSITORY", "")
    api_url = os.environ.get("GITHUB_API_URL", "https://api.github.com")
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN") or ""
    if not repository or not token:
        history = {"schema_version": SCHEMA_VERSION, "entries": []}
        output.write_text(json.dumps(history, indent=2) + "\n", encoding="utf-8")
        print(
            "Performance history unavailable: missing repository or token",
            file=sys.stderr,
        )
        return 0
    try:
        history = fetch_history(
            api_url, repository, token, args.branch, args.workflow, args.artifact_name
        )
        status = f"loaded {len(history['entries'])} history entries"
    except Exception as error:  # Best-effort reporting data, never the gate.
        history = {"schema_version": SCHEMA_VERSION, "entries": []}
        status = f"unavailable ({error})"
    output.write_text(
        json.dumps(history, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )
    print(f"Performance history: {status}", file=sys.stderr)
    return 0


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    run = sub.add_parser("run", help="run interleaved benchmark pairs and compare them")
    run.add_argument("--base-bin", required=True)
    run.add_argument("--head-bin", required=True)
    run.add_argument("--base-sha", required=True)
    run.add_argument("--head-sha", required=True)
    run.add_argument("--out", required=True)
    run.add_argument("--history")
    run.add_argument("--workload-id", default=DEFAULT_WORKLOAD_ID)
    run.add_argument("--seed", type=int, default=DEFAULT_SEED)
    run.add_argument("--pairs", type=int, default=DEFAULT_PAIRS)
    run.add_argument("--repetitions", type=int, default=DEFAULT_REPETITIONS)
    run.add_argument("--min-time", default=DEFAULT_MIN_TIME)
    run.add_argument("--min-warmup-time", default=DEFAULT_MIN_WARMUP_TIME)
    run.add_argument("--threshold", type=float, default=DEFAULT_THRESHOLD)
    run.add_argument("--confidence", type=float, default=DEFAULT_CONFIDENCE)
    run.add_argument("--bootstrap-samples", type=int, default=DEFAULT_BOOTSTRAP_SAMPLES)
    run.add_argument("--bootstrap-seed", type=int, default=DEFAULT_BOOTSTRAP_SEED)
    run.add_argument("--timeout-seconds", type=float, default=600.0)

    compare = sub.add_parser("compare", help="compare an existing paired manifest")
    compare.add_argument("--manifest", required=True)
    compare.add_argument("--history")
    compare.add_argument("--out", required=True)
    compare.add_argument("--threshold", type=float, default=DEFAULT_THRESHOLD)
    compare.add_argument("--confidence", type=float, default=DEFAULT_CONFIDENCE)
    compare.add_argument(
        "--bootstrap-samples", type=int, default=DEFAULT_BOOTSTRAP_SAMPLES
    )
    compare.add_argument("--bootstrap-seed", type=int, default=DEFAULT_BOOTSTRAP_SEED)

    fetch = sub.add_parser(
        "history-fetch", help="fetch the latest trusted history artifact"
    )
    fetch.add_argument("--output", required=True)
    fetch.add_argument("--workflow", default="performance.yml")
    fetch.add_argument("--branch", default="main")
    fetch.add_argument("--artifact-name", default="Performance-History-linux-x64")

    merge = sub.add_parser(
        "history-merge", help="append a report to the history artifact"
    )
    merge.add_argument("--history")
    merge.add_argument("--report", required=True)
    merge.add_argument("--output", required=True)
    merge.add_argument("--max-entries", type=int, default=MAX_HISTORY_ENTRIES)
    return parser


def main(argv=None):
    args = build_parser().parse_args(argv)
    try:
        if args.command == "history-fetch":
            return history_fetch_command(args)
        if args.command == "run":
            manifest_path = run_pairs(args)
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            history = parse_history_file(args.history)
            report = compare_manifest(
                manifest,
                history,
                args.threshold,
                args.confidence,
                args.bootstrap_samples,
                args.bootstrap_seed,
            )
            summary = write_report(report, args.out)
            print(summary)
            return report["gate"]["exit_code"]
        if args.command == "compare":
            manifest = json.loads(Path(args.manifest).read_text(encoding="utf-8"))
            history = parse_history_file(args.history)
            report = compare_manifest(
                manifest,
                history,
                args.threshold,
                args.confidence,
                args.bootstrap_samples,
                args.bootstrap_seed,
            )
            summary = write_report(report, args.out)
            print(summary)
            return report["gate"]["exit_code"]
        if args.command == "history-merge":
            history = parse_history_file(args.history)
            report = json.loads(Path(args.report).read_text(encoding="utf-8"))
            merged = merge_history(history, report, args.max_entries)
            output = Path(args.output)
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_text(
                json.dumps(merged, indent=2, sort_keys=True) + "\n", encoding="utf-8"
            )
            print(f"Performance history now has {len(merged['entries'])} entries")
            return 0
    except PerformanceError as error:
        print(f"performance-regression: {error}", file=sys.stderr)
        return 2
    raise AssertionError(args.command)


if __name__ == "__main__":
    sys.exit(main())
