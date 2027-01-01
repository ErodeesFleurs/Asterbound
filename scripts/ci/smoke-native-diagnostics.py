#!/usr/bin/env python3
"""Regression cases for the native diagnostic gate without a compiler dependency."""

import io
import json
import os
import subprocess
import sys
import unittest
from collections import Counter
from contextlib import redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ide"))
import copyprof_triage as copies
import diagnostic_triage as triage
import flow_gate as flows
import lint_artifact as artifact
import lint_report as gate
import lint_scope as scope
import sanitizer_triage as sanitizer


class CopyProfTest(unittest.TestCase):
    def test_paths_bytes_and_static_evidence_are_distinct(self):
        def log(size, address, caller):
            return [f"[copyprof] Destroyed unnecessary copy amounting to {size} bytes:\n",
                    f"    #0 0x{address} in ~Json /build/root/source/core/StarJson.cppm:27:2\n",
                    f"    #1 0x{address} in use /build/root/source/game/Consumer.cpp:{caller}:9\n"]

        def site(line):
            return dict(scope="production", file="source/game/Consumer.cpp", line=line, column=9,
                        signals=[dict(id=str(line), category="ownership", check="performance-unnecessary-value-param")])

        result = copies.summarize([("a", log(60, 10, 7) + log(100, 20, 8)),
                                   ("b", log(70, 30, 7)), ("modified", [])], [site(7), site(9)])
        self.assertEqual((result["reports"], result["bytes"]), (3, 230))
        first, second = result["hotspots"]
        self.assertEqual((first["reports"], first["bytes"], first["peak"]), (2, 130, 70))
        self.assertEqual(first["same_line"], ["source/game/Consumer.cpp:7"])
        self.assertEqual(first["same_file_only"], ["source/game/Consumer.cpp:9"])
        self.assertFalse(second["same_line"])
        self.assertEqual(result["logs"]["modified"], 0)

    def test_unsymbolized_and_invalid_stacks(self):
        header = "[copyprof] Destroyed unnecessary copy amounting to 120 bytes:"
        result = copies.summarize([("a", [header, " #0 0xffff (/bin/test+0x42)"])], [])
        self.assertEqual(result["no_project_frame"], 1)
        for lines in ([header], [header, " #1 0xab in foo"], ["[copyprof] invalid"]):
            with self.assertRaises(ValueError):
                list(copies.events(lines))


class SanitizerTest(unittest.TestCase):
    def test_thread_selection_separates_controls_and_unreviewed_captures(self):
        def capture(path, scope="production"):
            return {
                "file": "source/" + path,
                "scope": scope,
                "line": 1,
                "column": 1,
                "signals": [
                    {
                        "category": "concurrency",
                        "check": "asterbound-async-capture",
                        "id": path,
                    }
                ],
            }

        queue = [
            capture("game/StarUniverseConnection.cpp"),
            capture("game/StarContentRuntime.cpp"),
            capture("frontend/StarHttpClient.cpp"),
            capture("game/Unknown.cpp"),
            capture("test/fixture.cpp", "test"),
        ]
        rows, targets = sanitizer.plan(queue, True, tsan=True)
        self.assertEqual(
            [r["status"] for r in rows],
            ["pending", "not-selected", "not-selected", "manual-review"],
        )
        self.assertNotIn("game_tests", targets)
        self.assertIn("core_tests", targets)
        self.assertIn("tcp_loopback_tests", targets)
        _, headless = sanitizer.plan(queue, False, tsan=True)
        _, gui = sanitizer.plan(queue, False, tsan=True, with_http=True)
        self.assertEqual(
            gui["game_tests"] - headless["game_tests"], {"RootTest.LuaHttpCancellation"}
        )

    def test_tsan_reports_include_fatal_runtime_errors(self):
        for message in (
            "WARNING: ThreadSanitizer: data race",
            "FATAL: ThreadSanitizer: unexpected memory mapping",
        ):
            self.assertRegex(message, sanitizer.THREAD_REPORT)
        self.assertNotRegex("Running under ThreadSanitizer", sanitizer.THREAD_REPORT)

    def test_missing_and_skipped_are_not_evidence(self):
        cases = {"Suite.A", "Suite.B", "Suite.C", "Suite.D"}
        data = {
            "testsuites": [
                {
                    "name": "Suite",
                    "testsuite": [
                        {"name": "A", "status": "RUN", "result": "COMPLETED"},
                        {"name": "B", "status": "RUN", "result": "SKIPPED"},
                        {
                            "name": "C",
                            "status": "RUN",
                            "result": "COMPLETED",
                            "failures": [{"failure": "mismatch"}],
                        },
                    ],
                }
            ]
        }
        self.assertEqual(
            sanitizer.results(data, cases),
            {
                "Suite.A": "passed",
                "Suite.B": "skipped",
                "Suite.C": "failed",
                "Suite.D": "missing",
            },
        )
        with self.assertRaises(ValueError):
            sanitizer.results(data, {"Suite.A"})

    def test_selection_retains_unknown_and_excluded_sites(self):
        def row(file, line):
            return {
                "file": file,
                "line": line,
                "column": 1,
                "priority": "P0",
                "signals": [
                    {
                        "priority": "P0",
                        "check": "bugprone-use-after-move",
                        "id": str(line),
                    }
                ],
            }

        sites, targets = sanitizer.plan(
            [
                row("source/core/StarBiMap.cppm", 1),
                row("source/core/StarBiMap.cppm", 2),
                row("source/game/StarObject.cpp", 3),
                row("source/game/Unknown.cpp", 4),
            ],
            True,
        )
        self.assertEqual(
            [s["status"] for s in sites],
            ["pending", "pending", "not-selected", "unmapped"],
        )
        self.assertEqual(targets, {"core_tests": set(sites[0]["cases"])})


class ScopeTest(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(setattr, scope, "ROOT", scope.ROOT)
        scope.ROOT = Path(temp.name)
        # A hook may have exported a real repository's index or object directory.
        for key in list(os.environ):
            if key.startswith("GIT_"):
                self.addCleanup(os.environ.__setitem__, key, os.environ.pop(key))
        self.addCleanup(os.environ.pop, "GIT_CONFIG_GLOBAL")
        os.environ["GIT_CONFIG_GLOBAL"] = os.devnull
        self.git("init", "-q", "--template=")
        self.git("config", "user.name", "Scope Test")
        self.git("config", "user.email", "scope@example.invalid")
        self.source = scope.ROOT / "source"
        self.source.mkdir()
        (scope.ROOT / ".gitignore").write_text("ignored.cpp\n")
        (self.source / "a.cpp").write_text("int a;\n")
        (self.source / "b.cpp").write_text("int b;\n")
        self.git("add", ".")
        self.git("commit", "-qm", "fixture")

    def git(self, *args):
        subprocess.run(["git", *args], cwd=scope.ROOT, check=True)

    def test_worktree_and_commit_range_are_disjoint(self):
        (self.source / "committed.cpp").write_text("int c;\n")
        self.git("add", ".")
        self.git("commit", "-qm", "second fixture")
        (self.source / "ignored.cpp").touch()
        (scope.ROOT / "README.md").touch()
        self.assertEqual(scope.select_units([], ":worktree"), set())
        (self.source / "a.cpp").write_text("int x;\n")
        self.git("add", ".")
        (self.source / "b.cpp").write_text("int y;\n")
        (self.source / "new file.cppm").touch()
        self.assertEqual(
            scope._changed_units(":worktree"),
            {self.source / name for name in ("a.cpp", "b.cpp", "new file.cppm")},
        )
        self.assertEqual(scope._changed_units("HEAD^"), {self.source / "committed.cpp"})
        self.assertEqual(scope.select_units([], "HEAD"), set())
        self.assertIsNone(scope.select_units([], None))
        self.assertIsNone(scope.select_units([], ":worktree"))  # missing from CDB

    def test_worktree_falls_back_for_unknown_inputs_and_deletions(self):
        config = scope.ROOT / "CMakeLists.txt"
        config.touch()
        self.assertIsNone(scope._changed_units(":worktree"))
        config.unlink()
        (self.source / "a.cpp").rename(self.source / "renamed.cpp")
        self.assertIsNone(scope._changed_units(":worktree"))
        self.git("add", "-A")
        self.assertIsNone(scope._changed_units(":worktree"))
        self.assertEqual(scope._changed_units("HEAD"), set())


class GateTest(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(gate.lines.cache_clear)
        old = gate.ROOT, gate.BASELINES
        self.addCleanup(setattr, gate, "ROOT", old[0])
        self.addCleanup(setattr, gate, "BASELINES", old[1])
        gate.ROOT = Path(temp.name)
        gate.BASELINES = gate.ROOT / "baselines"
        gate.BASELINES.mkdir()
        self.source = gate.ROOT / "source/core/owner.cpp"
        self.source.parent.mkdir(parents=True)
        self.source.write_text("consume(std::move(data));\nread(data);\n")
        self.summary = gate.ROOT / "summary.md"
        self.move = {
            "check": "bugprone-use-after-move",
            "message": "data moved",
            "file": str(self.source),
            "line": 2,
            "compilerError": False,
            "error": False,
            "notes": [{"file": str(self.source), "line": 1}],
        }
        self.report = {
            "full": True,
            "completed": True,
            "interrupted": False,
            "unsaved": False,
            "failedTus": 0,
            "checkedTus": 3,
            "exitCode": 1,
            "findings": [self.move],
            "units": ["source/core/owner.cpp"],
        }
        self.enterContext(redirect_stdout(io.StringIO()))

    def test_flow_gate_preserves_targets_counts_and_partial_scope(self):
        row = dict(
            self.move,
            check="asterbound-fast-math",
            unit="source/core/owner.cpp",
            target="core.dir",
        )
        report = {"checks": [row["check"]], "findings": [row], "units": [row["unit"]]}
        counts, errors, _, _ = flows.inventory(report)
        self.assertTrue(flows.compare(report, True, Counter(), None)[2])
        self.assertFalse(flows.compare(report, True, errors, counts)[2])
        report["findings"].append(row)
        self.assertTrue(flows.compare(report, False, errors, counts)[2])
        report["findings"] = [dict(row, target="other.dir")]
        self.assertTrue(flows.compare(report, False, errors, counts)[2])
        report["findings"] = []
        self.assertFalse(flows.compare(report, False, errors, counts)[2])
        self.assertTrue(flows.compare(report, True, errors, counts)[2])

    def test_flow_inventory_requires_matching_origin_and_config(self):
        for name in ("DOWNLOAD", "SOURCE"):
            self.addCleanup(setattr, artifact, name, getattr(artifact, name))
            setattr(artifact, name, gate.ROOT / name)
        origin = {"run": "202", "sha": "abc"}
        artifact.SOURCE.write_text(json.dumps(origin))
        data = {
            "origin": origin,
            "flows": {"config": flows.config(), "checks": {"rule": {"site": 2}}},
        }
        artifact.DOWNLOAD.write_text(json.dumps(data))
        self.assertEqual(flows.previous()["rule"]["site"], 2)
        artifact.SOURCE.write_text("{}")
        self.assertIsNone(flows.previous())
        artifact.SOURCE.write_text(json.dumps(origin))
        data["flows"]["config"] = "changed"
        artifact.DOWNLOAD.write_text(json.dumps(data))
        self.assertIsNone(flows.previous())

    def test_triage_groups_sites_without_losing_targets(self):
        row = dict(
            self.move,
            check="asterbound-fast-math",
            column=4,
            unit="source/core/owner.cpp",
            target="core.dir",
        )
        reports = {
            "flow": {"findings": [row, dict(row, target="other.dir"), row]},
            "native": {"findings": [dict(self.move, column=4)]},
        }
        queue, counts = triage.collect(reports)
        self.assertEqual([site["priority"] for site in queue], ["P0"])
        self.assertEqual(sorted(s["count"] for s in queue[0]["signals"]), [1, 1, 2])
        self.assertEqual(counts.total(), 4)
        self.assertEqual(triage.compare(Counter(), counts, True)["resolved"], counts)
        self.assertIsNone(triage.compare(Counter(), counts, False)["resolved"])
        self.assertIsNone(triage.compare(counts, None, True)["added"])

    def test_triage_ranks_production_before_test_and_rejects_bad_inventory(self):
        item = dict(
            self.move,
            column=2,
            check="asterbound-wire-narrowing",
            unit="source/core/owner.cpp",
        )
        queue, _ = triage.collect(
            {"flow": {"findings": [dict(item, unit="source/test/case.cpp"), item]}}
        )
        self.assertEqual([s["priority"] for s in queue], ["P1", "P3"])
        self.assertIsNone(triage.baseline({"config": "old", "counts": {}}, "current"))
        self.assertIsNone(
            triage.baseline({"config": "current", "counts": {"a": -1}}, "current")
        )

    def test_flow_review_does_not_block_without_artifact(self):
        row = dict(self.move, unit="source/core/owner.cpp", target="core.dir")
        for check in (
            "asterbound-unchecked-expected",
            "asterbound-reentrant-borrow",
            "asterbound-lua-stack",
        ):
            report = {
                "checks": [check],
                "findings": [dict(row, check=check)],
                "units": [row["unit"]],
            }
            self.assertFalse(flows.compare(report, True, Counter(), None)[2])
        report["findings"][0]["message"] = (
            "Lua string 'data' used after losing its stack root"
        )
        self.assertTrue(flows.compare(report, True, Counter(), None)[2])
        report["findings"][0]["unit"] = "source/test/probe.cpp"
        self.assertFalse(flows.compare(report, True, Counter(), None)[2])

    def test_shifted_use_still_matches_but_changed_origin_does_not(self):
        gate.refresh(self.report, [self.move["check"]])
        self.source.write_text("\nconsume(std::move(data));\nread(data);\n")
        gate.lines.cache_clear()
        self.move["line"] += 1
        self.move["notes"][0]["line"] += 1
        gate.compare(self.report, 1, self.summary)
        self.source.write_text("\nqueue(std::move(data));\nread(data);\n")
        gate.lines.cache_clear()
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 1, self.summary)

    def test_duplicate_and_per_rule_refresh(self):
        gate.refresh(self.report, [self.move["check"]])
        warning = dict(self.move, check="performance-unnecessary-value-param")
        self.report["findings"].append(warning)
        gate.compare(self.report, 1, self.summary)
        self.assertIn("warning | 1 | 1", self.summary.read_text())
        self.report["findings"].append(self.move)
        gate.refresh(self.report, [warning["check"]])
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 1, self.summary)
        self.assertIn("error | 2 | 1", self.summary.read_text())

    def test_partial_scan_never_claims_resolution(self):
        gate.refresh(self.report, [self.move["check"]])
        self.report["findings"] = []
        gate.compare(dict(self.report, full=False), 3, self.summary)
        self.assertIn("error | 0 | 0 | —", self.summary.read_text())
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 3, self.summary)

    def test_binding_parameters_are_classified_independently(self):
        self.source.write_text(
            "void stat(std::shared_ptr<Entity> entity, String name);\\n"
        )
        check = "performance-unnecessary-value-param"
        entity = dict(
            self.move,
            line=1,
            check=check,
            message="parameter of type 'std::shared_ptr<Entity>'",
        )
        name = dict(entity, message="parameter of type 'String'")
        self.assertEqual(gate.category(check, entity), "ownership")
        self.assertEqual(gate.category(check, name), "copy")

    def test_trusted_default_branch_runs_only(self):
        run = {
            "event": "schedule",
            "head_branch": "main",
            "conclusion": "success",
            "head_repository": {"full_name": "org/project"},
        }
        for event in ("schedule", "workflow_dispatch"):
            self.assertTrue(
                artifact.trusted_run(dict(run, event=event), "org/project", "main")
            )
        for change in (
            {"event": "pull_request"},
            {"head_branch": "topic"},
            {"conclusion": "failure"},
            {"head_repository": None},
            {"head_repository": {"full_name": "fork/project"}},
        ):
            self.assertFalse(artifact.trusted_run(run | change, "org/project", "main"))

    def test_ci_without_compatible_artifact_never_calls_old_warnings_new(self):
        for key in ("SOURCE", "DOWNLOAD"):
            self.addCleanup(setattr, artifact, key, getattr(artifact, key))
            setattr(artifact, key, gate.ROOT / key)
        warning = dict(self.move, check="performance-unnecessary-value-param")
        report = dict(self.report, full=False, findings=[warning, warning])
        inputs = {"versions": ["clang", "clice", "tidy"], "config": "current"}
        origin = {"repository": "org/project", "run": "42", "sha": "a" * 40}
        checks, _ = gate.groups(dict(report, findings=[warning, self.move]))
        payload = {"origin": origin, "inputs": inputs, "checks": checks}
        artifact.SOURCE.write_text(json.dumps(origin))
        for candidate in (
            None,
            "{",
            dict(payload, origin=dict(origin, run="41")),
            dict(payload, inputs=dict(inputs, config="other")),
            dict(payload, inputs=dict(inputs, versions=["older"])),
            dict(payload, checks={"bad": {"key": -1}}),
        ):
            if candidate is not None:
                artifact.DOWNLOAD.write_text(
                    candidate if isinstance(candidate, str) else json.dumps(candidate)
                )
            gate.compare(report, 1, self.summary, ci_inputs=inputs)
            self.assertIn("warning | 2 | — | —", self.summary.read_text())
        artifact.DOWNLOAD.write_text(json.dumps(payload))
        gate.compare(report, 1, self.summary, ci_inputs=inputs)
        self.assertIn("warning | 2 | 1 | —", self.summary.read_text())
        # Even a matching artifact cannot grant exemptions to a blocking check.
        with self.assertRaises(SystemExit):
            gate.compare(self.report, 1, self.summary, ci_inputs=inputs)

    def test_new_lifetime_and_correctness_errors_block_even_without_inventory(self):
        for check in (
            "bugprone-capturing-this-in-member-variable",
            "cppcoreguidelines-avoid-capturing-lambda-coroutines",
            "bugprone-misplaced-pointer-arithmetic-in-alloc",
            "bugprone-suspicious-memset-usage",
            "bugprone-optional-value-conversion",
            "bugprone-chained-comparison",
            "bugprone-suspicious-semicolon",
        ):
            report = dict(
                self.report, full=False, findings=[dict(self.move, check=check)]
            )
            with self.subTest(check=check), self.assertRaises(SystemExit):
                gate.compare(report, 1, self.summary, ci_inputs={})
        report = dict(
            self.report,
            findings=[
                dict(self.move, check="bugprone-return-const-ref-from-parameter")
            ],
        )
        gate.compare(report, 1, self.summary, ci_inputs={})

    def test_rejects_incomplete_reports(self):
        for bad in (
            {"checkedTus": 2},
            {"failedTus": 1},
            {"interrupted": True},
            {"completed": False},
            {"unsaved": True},
            {"exitCode": 2},
            {"findings": [dict(self.move, compilerError=True)]},
            {"findings": [dict(self.move, file="", line=0, check="clang-tidy-config")]},
        ):
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                gate.validate(self.report | bad, 3)


if __name__ == "__main__":
    unittest.main()
