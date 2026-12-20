#!/usr/bin/env python3
"""Exercise performance comparison statistics, history and determinism gates."""

import copy
import io
import json
import math
from pathlib import Path
from runpy import run_path
from tempfile import TemporaryDirectory
import threading
import unittest
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import urllib.parse

ROOT = Path(__file__).with_name("performance-regression.py")
regression = run_path(str(ROOT))
GATE = run_path(str(Path(__file__).with_name("run-determinism-gate.py")))

PerformanceError = regression["PerformanceError"]
analyze_ratios = regression["analyze_ratios"]
bootstrap_median_ci = regression["bootstrap_median_ci"]
compare_manifest = regression["compare_manifest"]
workload_config = regression["workload_config"]
runner_fingerprint = regression["runner_fingerprint"]
fine = math.isfinite


def metadata(run_id="100", attempt="1", base="a" * 40, head="b" * 40):
    value = {
        "repository": "fixture/repo",
        "workflow": "Performance regression",
        "run_id": run_id,
        "run_attempt": attempt,
        "event": "push",
        "ref": "refs/heads/main",
        "base_ref": "",
        "default_branch": "main",
        "base_sha": base,
        "head_sha": head,
        "timestamp": "2026-12-17T00:00:00Z",
        "runner_os": "Linux",
        "runner_arch": "X64",
        "runner_name": "fixture",
        "image_os": "ubuntu24",
        "image_version": "20261201",
        "cpu_model": "Fixture CPU",
        "cpu_count": 4,
        "affinity_cpus": [0, 1, 2, 3],
        "kernel": "fixture-kernel",
    }
    value["runner_fingerprint"] = runner_fingerprint(value)
    return value


def make_manifest(
    base_values=None, head_values=None, *, pairs=4, repetitions=2, unit="ns", threads=1
):
    """Build a valid manifest with identical base/head values by default."""
    workload = workload_config(pairs=pairs, repetitions=repetitions)
    binaries = [item["binary"] for item in workload["workloads"]]
    default = {
        "core_benchmarks": {"Clock/AdjustRunning": 100.0},
        "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
    }
    base = copy.deepcopy(default)
    head = copy.deepcopy(default)
    if base_values is not None:
        base = base_values
    if head_values is not None:
        head = head_values
    meta = metadata()
    runs = []
    for pair in range(pairs):
        order = "AB" if pair % 2 == 0 else "BA"
        for label in order:
            revision = "base" if label == "A" else "head"
            source = base if revision == "base" else head
            for binary in binaries:
                iterations = []
                for name, values in sorted(source.get(binary, {}).items()):
                    if isinstance(values, (int, float)):
                        samples = [float(values)] * repetitions
                    elif (
                        isinstance(values, list)
                        and values
                        and isinstance(values[0], list)
                    ):
                        samples = [float(value) for value in values[pair]]
                    else:
                        samples = [float(value) for value in values]
                    for index, sample in enumerate(samples[:repetitions]):
                        iterations.append(
                            {
                                "name": name,
                                "real_time": sample,
                                "cpu_time": sample,
                                "time_unit": unit,
                                "threads": threads,
                                "repetitions": repetitions,
                                "repetition_index": index,
                            }
                        )
                runs.append(
                    {
                        "pair": pair,
                        "order": order,
                        "revision": revision,
                        "sha": meta["base_sha"]
                        if revision == "base"
                        else meta["head_sha"],
                        "workload_id": workload["id"],
                        "seed": workload["seed"],
                        "binary": binary,
                        "filter": next(
                            item["filter"]
                            for item in workload["workloads"]
                            if item["binary"] == binary
                        ),
                        "context": {
                            "seed": str(workload["seed"]),
                            "workload": workload["id"],
                            "revision": revision,
                            "pair": str(pair),
                        },
                        "iterations": iterations,
                    }
                )
    return {"schema_version": 1, "metadata": meta, "workload": workload, "runs": runs}


def values_for(samples_by_pair):
    return {f"Clock/AdjustRunning": samples_by_pair}


class StatisticsTests(unittest.TestCase):
    def test_bootstrap_constant_values(self):
        point, low, high = bootstrap_median_ci([[1.0, 1.0], [1.0, 1.0]], samples=100)
        self.assertEqual((point, low, high), (1.0, 1.0, 1.0))

    def test_bootstrap_confidence_and_validation(self):
        point, low, high = bootstrap_median_ci(
            [[0.0, 0.1], [0.2, 0.3], [1.0, 2.0]], confidence=0.9, samples=500, seed=7
        )
        self.assertTrue(low <= point <= high)
        for bad in ([], [[]], [[float("nan")]], [[1.0]]):
            if bad == [[1.0]]:
                continue
            with self.assertRaises(PerformanceError):
                bootstrap_median_ci(bad)
        with self.assertRaises(PerformanceError):
            bootstrap_median_ci([[1.0]], confidence=1.0)
        with self.assertRaises(PerformanceError):
            bootstrap_median_ci([[1.0]], samples=0)

    def test_quantile_linear_interpolation(self):
        q = regression["quantile"]
        for values, probability, expected in (
            ([10], 0.5, 10),
            ([0, 10], 0.25, 2.5),
            ([0, 10], 0.5, 5.0),
            ([0, 10], 0.75, 7.5),
        ):
            self.assertAlmostEqual(q(values, probability), expected)
        with self.assertRaises(PerformanceError):
            q([], 0.5)

    def test_deterministic_seeded_bootstrap(self):
        clusters = [[0.1, 0.2], [0.25, 0.15], [0.05, 0.4]]
        first = analyze_ratios(clusters, samples=300, seed=99)
        second = analyze_ratios(copy.deepcopy(clusters), samples=300, seed=99)
        self.assertEqual(first, second)
        self.assertTrue(fine(first["ratio"]))
        self.assertLessEqual(first["ci_low"], first["ratio"])
        self.assertGreaterEqual(first["ci_high"], first["ratio"])

    def test_clear_regression_and_improvement(self):
        regression_result = analyze_ratios(
            [[math.log(1.2)] * 4 for _ in range(4)], samples=300
        )
        self.assertEqual(regression_result["status"], "regression")
        self.assertGreater(regression_result["ci_low"], 1.05)
        improvement_result = analyze_ratios(
            [[math.log(0.8)] * 4 for _ in range(4)], samples=300
        )
        self.assertEqual(improvement_result["status"], "improvement")
        self.assertLess(improvement_result["ci_high"], 0.95)

    def test_small_consistent_regression_below_threshold(self):
        result = analyze_ratios([[math.log(1.03)] * 2 for _ in range(4)], samples=300)
        self.assertEqual(result["status"], "within_noise")

    def test_single_extreme_sample_is_robust(self):
        clusters = [[0.0, math.log(10.0)], [0.0, 0.0], [0.0, 0.0], [0.0, 0.0]]
        result = analyze_ratios(clusters, samples=500)
        self.assertAlmostEqual(result["ratio"], 1.0)
        self.assertEqual(result["status"], "within_noise")

    def test_wide_noise_is_not_a_regression(self):
        clusters = [[math.log(0.5), math.log(2.0)] for _ in range(4)]
        result = analyze_ratios(clusters, samples=500)
        self.assertEqual(result["status"], "within_noise")
        self.assertLessEqual(result["ci_low"], 1.0)
        self.assertGreaterEqual(result["ci_high"], 1.0)

    def test_half_pairs_worse_requires_consistent_majority(self):
        clusters = [
            [math.log(1.2), math.log(1.2)],
            [math.log(1.2), math.log(1.2)],
            [math.log(1.04), math.log(1.04)],
            [math.log(1.04), math.log(1.04)],
        ]
        result = analyze_ratios(clusters, samples=500)
        self.assertEqual(result["worse_pairs"], 2)
        self.assertEqual(result["status"], "within_noise")

    def test_mad_ignores_outlier(self):
        self.assertAlmostEqual(regression["mad"]([1, 1, 1, 1, 100]), 0.0)


class ManifestComparisonTests(unittest.TestCase):
    def test_clear_regression_fails_gate(self):
        base = {
            "core_benchmarks": {"Clock/AdjustRunning": 100.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
        }
        head = {
            "core_benchmarks": {"Clock/AdjustRunning": 120.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 600.0},
        }
        report = compare_manifest(make_manifest(base, head), bootstrap_samples=300)
        self.assertFalse(report["gate"]["passed"])
        self.assertEqual(report["gate"]["exit_code"], 1)
        self.assertEqual(
            report["regressions"],
            [
                "core_benchmarks::Clock/AdjustRunning",
                "worker_benchmarks::simulation_batch<false>/256/real_time",
            ],
        )

    def test_identical_and_improved_pass(self):
        report = compare_manifest(make_manifest(), bootstrap_samples=200)
        self.assertTrue(report["gate"]["passed"])
        base = {
            "core_benchmarks": {"Clock/AdjustRunning": 100.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
        }
        head = {
            "core_benchmarks": {"Clock/AdjustRunning": 80.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
        }
        report = compare_manifest(make_manifest(base, head), bootstrap_samples=200)
        self.assertTrue(report["gate"]["passed"])
        self.assertEqual(
            report["improvements"], ["core_benchmarks::Clock/AdjustRunning"]
        )

    def test_missing_benchmark_is_reported_not_gating(self):
        base = {
            "core_benchmarks": {"Clock/AdjustRunning": 100.0, "Clock/Old": 10.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
        }
        head = {
            "core_benchmarks": {"Clock/AdjustRunning": 100.0, "Clock/New": 10.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
        }
        report = compare_manifest(make_manifest(base, head), bootstrap_samples=100)
        self.assertTrue(report["gate"]["passed"])
        self.assertEqual(
            report["unmatched"]["core_benchmarks"]["base_only"], ["Clock/Old"]
        )
        self.assertEqual(
            report["unmatched"]["core_benchmarks"]["head_only"], ["Clock/New"]
        )

    def test_manifest_validation_edges(self):
        manifest = make_manifest()
        broken = copy.deepcopy(manifest)
        broken["metadata"]["runner_fingerprint"] = "0" * 64
        with self.assertRaises(PerformanceError):
            compare_manifest(broken)
        broken = copy.deepcopy(manifest)
        broken["workload"]["seed"] = 1
        with self.assertRaises(PerformanceError):
            compare_manifest(broken)
        broken = copy.deepcopy(manifest)
        broken["runs"][0]["context"]["seed"] = "999"
        with self.assertRaises(PerformanceError):
            compare_manifest(broken)
        broken = copy.deepcopy(manifest)
        broken["runs"][0]["iterations"][0]["real_time"] = 0.0
        with self.assertRaises(PerformanceError):
            compare_manifest(broken)
        broken = copy.deepcopy(manifest)
        broken["runs"][0]["iterations"][0]["real_time"] = float("inf")
        with self.assertRaises(PerformanceError):
            compare_manifest(broken)
        broken = copy.deepcopy(manifest)
        broken["runs"][0]["order"] = "BA"
        with self.assertRaises(PerformanceError):
            compare_manifest(broken)
        broken = copy.deepcopy(manifest)
        broken["runs"] = broken["runs"][::2]
        with self.assertRaises(PerformanceError):
            compare_manifest(broken)

    def test_unit_and_thread_mismatch_rejected(self):
        manifest = make_manifest()
        head = copy.deepcopy(manifest)
        for run in head["runs"]:
            if run["revision"] == "head":
                for row in run["iterations"]:
                    row["time_unit"] = "us"
        with self.assertRaises(PerformanceError):
            compare_manifest(head)
        threads = copy.deepcopy(manifest)
        for run in threads["runs"]:
            if run["revision"] == "head":
                for row in run["iterations"]:
                    row["threads"] = 2
        with self.assertRaises(PerformanceError):
            compare_manifest(threads)

    def test_time_units_normalize_to_ns(self):
        manifest = make_manifest(unit="us")
        report = compare_manifest(manifest, bootstrap_samples=50)
        item = report["benchmarks"]["core_benchmarks::Clock/AdjustRunning"]
        self.assertAlmostEqual(item["base_median_ns"], 100000.0)
        self.assertAlmostEqual(item["head_median_ns"], 100000.0)
        self.assertAlmostEqual(item["base_median_unit"], 100.0)

    def test_pairs_must_be_at_least_two(self):
        with self.assertRaises(PerformanceError):
            workload_config(pairs=1)
        with self.assertRaises(PerformanceError):
            workload_config(repetitions=0)

    def test_no_common_benchmark_rejected(self):
        base = {
            "core_benchmarks": {"Clock/AdjustRunning": 100.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
        }
        head = {
            "core_benchmarks": {"Clock/Other": 100.0},
            "worker_benchmarks": {"simulation_batch<false>/256/real_time": 500.0},
        }
        with self.assertRaises(PerformanceError):
            compare_manifest(make_manifest(base, head))


class HistoryTests(unittest.TestCase):
    def test_history_merge_dedupe_retention_and_trend(self):
        report1 = compare_manifest(make_manifest(), bootstrap_samples=100)
        report1["metadata"]["run_id"] = "10"
        report1["metadata"]["timestamp"] = "2026-12-17T00:00:00Z"
        merged = regression["merge_history"](None, report1, max_entries=2)
        self.assertEqual(len(merged["entries"]), 1)
        again = regression["merge_history"](merged, report1, max_entries=2)
        self.assertEqual(len(again["entries"]), 1)
        report2 = copy.deepcopy(report1)
        report2["metadata"]["run_id"] = "11"
        report2["metadata"]["timestamp"] = "2026-12-17T01:00:00Z"
        report2["metadata"]["head_sha"] = "c" * 40
        report2["benchmarks"]["core_benchmarks::Clock/AdjustRunning"][
            "head_median_ns"
        ] *= 1.1
        merged = regression["merge_history"](again, report2, max_entries=2)
        self.assertEqual([entry["run_id"] for entry in merged["entries"]], ["10", "11"])
        report3 = copy.deepcopy(report2)
        report3["metadata"]["run_id"] = "12"
        report3["metadata"]["timestamp"] = "2026-12-17T02:00:00Z"
        merged = regression["merge_history"](merged, report3, max_entries=2)
        self.assertEqual([entry["run_id"] for entry in merged["entries"]], ["11", "12"])
        trend = regression["history_trend"](merged, report3)
        self.assertTrue(trend["available"])
        self.assertEqual(trend["previous"]["run_id"], "11")
        # Excluding the current run leaves run 12; head medians match so delta is 0.
        report4 = copy.deepcopy(report3)
        report4["metadata"]["run_id"] = "13"
        trend = regression["history_trend"](merged, report4)
        self.assertEqual(trend["previous"]["run_id"], "12")
        self.assertAlmostEqual(
            trend["trend"]["core_benchmarks::Clock/AdjustRunning"], 0.0
        )

    def test_history_ignores_mismatched_runner_and_malformed(self):
        report = compare_manifest(make_manifest(), bootstrap_samples=50)
        entry = regression["summarize_report_for_history"](report, 30)
        entry["runner_fingerprint"] = "f" * 64
        history = {"schema_version": 1, "entries": [entry]}
        trend = regression["history_trend"](history, report)
        self.assertFalse(trend["available"])
        self.assertTrue(any("fingerprint differs" in note for note in trend["notes"]))
        malformed = {"schema_version": 99, "entries": []}
        trend = regression["history_trend"](malformed, report)
        self.assertFalse(trend["available"])
        self.assertTrue(any("ignored" in note for note in trend["notes"]))

    def test_history_artifact_zip_is_validated(self):
        history = {"schema_version": 1, "entries": []}
        buffer = io.BytesIO()
        with zipfile.ZipFile(buffer, "w") as archive:
            archive.writestr("history.json", json.dumps(history))
        parsed = regression["history_json_from_artifact"](buffer.getvalue())
        self.assertEqual(parsed["entries"], [])
        with self.assertRaises(PerformanceError):
            regression["history_json_from_artifact"](b"not-a-zip")
        empty = io.BytesIO()
        with zipfile.ZipFile(empty, "w") as archive:
            archive.writestr("other.json", "{}")
        with self.assertRaises(PerformanceError):
            regression["history_json_from_artifact"](empty.getvalue())

    def test_trusted_history_run_filter(self):
        trusted = {
            "id": 7,
            "event": "push",
            "status": "completed",
            "conclusion": "success",
            "head_branch": "main",
            "head_repository": {"full_name": "fixture/repo"},
            "repository": {"full_name": "fixture/repo"},
            "path": ".github/workflows/performance.yml",
        }
        check = regression["trusted_workflow_run"]
        self.assertTrue(check(trusted, "fixture/repo", "main", "performance.yml"))
        for override in (
            {"event": "pull_request"},
            {"event": "pull_request_target"},
            {"head_branch": "other"},
            {"conclusion": "failure"},
            {"head_repository": {"full_name": "fork/repo"}},
            {"repository": {"full_name": "other/repo"}},
            {"path": ".github/workflows/build.yml"},
        ):
            self.assertFalse(
                check(
                    {**trusted, **override}, "fixture/repo", "main", "performance.yml"
                )
            )

    def test_fetch_history_redirect_does_not_leak_token(self):
        history = {
            "schema_version": 1,
            "entries": [
                {
                    "run_id": "5",
                    "run_attempt": "1",
                    "timestamp": "2026-12-17T00:00:00Z",
                    "runner_fingerprint": "x",
                    "workload_fingerprint": "y",
                    "benchmarks": {},
                }
            ],
        }
        archive = io.BytesIO()
        with zipfile.ZipFile(archive, "w") as zip_file:
            zip_file.writestr("history.json", json.dumps(history))
        zip_bytes = archive.getvalue()
        seen_redirect_auth = []

        class BlobHandler(BaseHTTPRequestHandler):
            def log_message(self, format, *args):
                pass

            def do_GET(self):
                seen_redirect_auth.append(self.headers.get("Authorization"))
                self.send_response(200)
                self.send_header("Content-Length", str(len(zip_bytes)))
                self.end_headers()
                self.wfile.write(zip_bytes)

        blob_server = ThreadingHTTPServer(("127.0.0.1", 0), BlobHandler)
        blob_thread = threading.Thread(target=blob_server.serve_forever, daemon=True)
        blob_thread.start()

        class ApiHandler(BaseHTTPRequestHandler):
            def log_message(self, format, *args):
                pass

            def respond(self, payload, status=200):
                body = json.dumps(payload).encode()
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self):
                if self.headers.get("Authorization") != "Bearer fixture-token":
                    self.respond({"message": "unauthorized"}, 401)
                    return
                parsed = urllib.parse.urlsplit(self.path)
                if parsed.path.endswith("/runs"):
                    self.respond(
                        {
                            "workflow_runs": [
                                {
                                    "id": 55,
                                    "event": "push",
                                    "status": "completed",
                                    "conclusion": "success",
                                    "head_branch": "main",
                                    "head_repository": {"full_name": "fixture/repo"},
                                    "repository": {"full_name": "fixture/repo"},
                                    "path": ".github/workflows/performance.yml",
                                    "created_at": "2026-12-17T00:00:00Z",
                                }
                            ]
                        }
                    )
                elif parsed.path == "/repos/fixture/repo/actions/runs/55/artifacts":
                    self.respond(
                        {
                            "artifacts": [
                                {
                                    "id": 77,
                                    "name": "Performance-History-linux-x64",
                                    "expired": False,
                                    "created_at": "2026-12-17T00:00:00Z",
                                }
                            ]
                        }
                    )
                elif parsed.path == "/repos/fixture/repo/actions/artifacts/77/zip":
                    self.send_response(302)
                    self.send_header(
                        "Location", f"http://127.0.0.1:{blob_server.server_port}/blob"
                    )
                    self.end_headers()
                else:
                    self.respond({"message": "not found"}, 404)

        api_server = ThreadingHTTPServer(("127.0.0.1", 0), ApiHandler)
        api_thread = threading.Thread(target=api_server.serve_forever, daemon=True)
        api_thread.start()
        try:
            fetched = regression["fetch_history"](
                f"http://127.0.0.1:{api_server.server_port}",
                "fixture/repo",
                "fixture-token",
                "main",
                "performance.yml",
                "Performance-History-linux-x64",
            )
            self.assertEqual(fetched["entries"][0]["run_id"], "5")
            self.assertEqual(seen_redirect_auth, [None])
        finally:
            api_server.shutdown()
            api_server.server_close()
            blob_server.shutdown()
            blob_server.server_close()
            api_thread.join(timeout=5)
            blob_thread.join(timeout=5)


class RunnerAndGateTests(unittest.TestCase):
    def test_gate_parser_rejects_empty_disabled_and_failed(self):
        parse = GATE["parse_gtest_report"]
        with TemporaryDirectory() as directory:
            path = Path(directory) / "result.json"
            good = {
                "tests": 1,
                "failures": 0,
                "errors": 0,
                "disabled": 0,
                "testsuites": [
                    {
                        "name": "WorldReplay",
                        "testsuite": [
                            {
                                "name": "RoundTrip",
                                "status": "RUN",
                                "result": "COMPLETED",
                            }
                        ],
                    }
                ],
            }
            path.write_text(json.dumps(good))
            parsed = parse(path, "fixture", "WorldReplay")
            self.assertEqual(parsed["tests"], 1)
            for update, message in (
                ({"tests": 0, "testsuites": []}, "zero"),
                ({"failures": 1}, "fail"),
                ({"errors": 1}, "error"),
                ({"disabled": 1}, "disabled"),
            ):
                bad = copy.deepcopy(good)
                bad.update(update)
                path.write_text(json.dumps(bad))
                with self.assertRaises(GATE["GateError"]):
                    parse(path, "fixture", "WorldReplay")
            path.write_text("{")
            with self.assertRaises(GATE["GateError"]):
                parse(path, "fixture", "WorldReplay")
            good["testsuites"][0]["name"] = "Other"
            path.write_text(json.dumps(good))
            with self.assertRaises(GATE["GateError"]):
                parse(path, "fixture", "WorldReplay")


if __name__ == "__main__":
    unittest.main(verbosity=2)
