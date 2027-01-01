#!/usr/bin/env python3
"""Run separate ASan/UBSan or TSan regressions for native review sites on Linux."""

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from collections import Counter, defaultdict
from pathlib import Path

from diagnostic_triage import BUILD, REPORTS, ROOT, load_reports

# These are consumer tests, not line-coverage assertions. Use exact names so a
# renamed case cannot disappear behind a broader, still successful suite filter.
NUMERIC = {
    "core/StarDataStream.cppm": (
        "game_logic_tests",
        "DamageValueTest.RequestAndNotificationRetainLegacyLayout",
    ),
    "core/StarFormattedJson.cpp": (
        "core_tests",
        "FormattedJsonTest.NumberFormatPreservation",
        "FormattedJsonTest.CreateRetainsExactNestedValuesAndFloatingTags",
    ),
    "core/StarLua.cpp": (
        "core_tests",
        "LuaTest.Integers",
        "LuaTest.NumericCallbackPreservesIntegerPrecisionAndCheckedCoercion",
    ),
    "core/StarLua.cppm": (
        "core_tests",
        "LuaTest.NumericCallbackPreservesIntegerPrecisionAndCheckedCoercion",
    ),
    "core/StarNetElementFloatFields.cppm": ("core_tests", "NetElements.DataRounding"),
    "game/StarParticleManager.cpp": (
        "game_tests",
        "ParticlePresentation.VisualRowsMatchStandaloneAcrossWrapAndMixedCompaction",
        "ParticlePresentation.BatchedFramesMatchSerialAcrossPayloadChangesAndCompaction",
    ),
    "game/StarSpawner.cpp": (
        "game_tests",
        "SpawnTest.CelestialCoordinatorLua55Migration",
    ),
    "game/StarWorldStorage.cpp": (
        "game_tests",
        "WorldGeneration.SharedPopulationBudgetResumesAcrossWarpAndPartialSave",
    ),
}
MOVES = {
    "core/StarBiMap.cppm": (
        "core_tests",
        "BiMapTest.SharedInputIsCopiedBeforeItsOnlyMove",
        "BiMapTest.SharedInputIsReadBeforeDestructiveKeyConversion",
        "BiMapTest.SharedMoveOnlyInputIsRejectedWithoutConsumption",
    ),
    "game/StarActorMovementController.cpp": (
        "game_tests",
        "MovementController.PreservesReadOnlyBounceAndNullPolicies",
        "MovementController.TerrainContactPreservesPositionAndVelocity",
    ),
    "game/StarChatProcessor.cpp": (
        "game_logic_tests",
        "ChatRouting.ChannelMembershipExistsOnlyForConnectedMembers",
        "ChatRouting.WhispersValidateBothEndpointsBeforeCommandsOrEcho",
    ),
    "game/StarDamageManager.cpp": (
        "game_tests",
        "DamageManagerTest.RemoteHitAndDamagePreserveOwnersOrderAndPayload",
        "DamageManagerTest.PreservesShooterAndAttributesLocalAndRemoteFailures",
    ),
    "game/StarEffectEmitter.cpp": (
        "game_tests",
        "EffectSourceTest.RetriesOnlyUnacceptedEventsWithoutNewDraws",
    ),
    "game/StarEntityMessagePromiseQueue.cppm": (
        "game_logic_tests",
        "WorldEntityMessageQueue.ReentrantReplacementSurvivesNestedDrainAndGrowth",
    ),
    "game/StarNetPacketSocket.cpp": (
        "tcp_loopback_tests",
        "UniverseConnections.FragmentedEntryFencesLaterPacketsAndRestoresLegacyProperties",
    ),
    "game/StarObject.cpp": (
        "game_tests",
        "ObjectRenderTest.BadEmitterAndSmashMediaPreserveSiblingsAndDrops",
    ),
    "game/StarParticle.cpp": (
        "game_tests",
        "ParticleValue.MovesTransferPayloadAndAnimationAndPreserveSelfAssignment",
        "ParticlePresentation.BirthDeathCompactionAndClearKeepStableIdentities",
    ),
    "game/StarUniverseConnection.cpp": (
        "tcp_loopback_tests",
        "UniverseConnections.All",
        "UniverseConnections.PreparedSendRemovalDrainsInOrder",
    ),
    "game/StarWorldParameters.cpp": (
        "game_tests",
        "WorldParameters.WorldKindsRetainDefaultsAndSharedTrackPrecedence",
    ),
    "game/StarWorldPresentation.cpp": (
        "game_tests",
        "HumanoidRenderTest.HiddenPresentationDiscardsOneShotsButRetainsLoops",
        "SpawnTest.PresentationRemovalCollectsOnceAndIsolatesSlaveFailures",
    ),
    "rendering/StarTextPainter.cpp": (
        "frontend_tests",
        "GuiContext.HotReloadRefreshesDrawAndRetriesInvalidTimeout",
        "FuelWidget.LayersClippingReloadAndTextState",
    ),
}
ROUTES = {"asterbound-fast-math": NUMERIC, "bugprone-use-after-move": MOVES}
ASSET_TARGETS = {"game_tests", "frontend_tests"}
SANITIZER = re.compile(
    r"(?:ERROR|SUMMARY|WARNING): (?:AddressSanitizer|LeakSanitizer|UndefinedBehaviorSanitizer)|AddressSanitizer:DEADLYSIGNAL|runtime error:"
)


# A returned closure is not necessarily scheduled. Select consumers of actual
# dispatch sites and the worker partition; leave other captures in the report.
THREAD_ROUTES = {
    "game/StarUniverseConnection.cpp": (
        "tcp_loopback_tests",
        "UniverseConnections.StoppedEncoderPreservesAcceptedBatches",
        "UniverseConnections.ShardCallbacksReenterAndRemovalReturnsUnprocessedQueues",
        "UniverseConnections.FragmentedEntryFencesLaterPacketsAndRestoresLegacyProperties",
    ),
    "game/StarSimulationGraph.cppm": (
        "game_logic_tests",
        "SimulationDifferential.JoinedWavesPublishOnOwnerAndRecoverAfterFailureAndStop",
        "SimulationDifferential.ConcurrentWorldsDrainNestedWorkWithoutSharingResults",
        "SimulationDifferential.WorkerWaveStopSkipsUnstartedJobsAndPreservesErrors",
    ),
    "game/StarContentRuntime.cpp": (
        "game_tests",
        "ContentRuntime.SupersededRequestsMergeCancelAndDrainWithoutLatePublication",
        "ContentRuntime.RetainedGenerationSharesBlobsUntilLastGraphLease",
    ),
    "game/StarResourceLoader.cpp": (
        "game_tests",
        "ResourceLoader.StopDrainsActiveLoadAndSkipsNewWork",
        "ResourceLoader.ClosedScopeCompletesInlineAsStopped",
    ),
    "game/StarWorldGeneration.cpp": (
        "game_tests",
        "WorldGeneration.ParallelBaseTilesFailureKeepsTilesAndRetrySucceeds",
        "WorldGeneration.SharedPopulationBudgetResumesAcrossWarpAndPartialSave",
    ),
    "frontend/StarHttpClient.cpp": ("game_tests", "RootTest.LuaHttpCancellation"),
}
# Run the scheduling and allocation contracts even when their own files have
# no findings. A passing control must never be attributed to an unrelated site.
THREAD_CONTROLS = {
    "core_tests": (
        "WorldBudget.MixedWorldsBoundOccupancyAndDrainAllTurns",
        "WorkerPoolTest.StopCancelsQueuedWorkAndRestartUsesFreshWorkers",
        "WorkerPoolTest.ReconfigurationRetiresOnlyThePreviousWorkerGeneration",
        "Thread.FinishReleasesCapturesOutsideJoinBeforeReturning",
        "ExecutionScope.ConcurrentStopAndAdmissionCompleteExactlyOnce",
        "ExecutionScope.DestructionWaitsForCooperativeStopReceiverAndCaptures",
        "SimulationBatches.DrainsBorrowedWorkAndReturnsFirstLogicalFailure",
        "MemoryTest.FirstAllocationOnFreshThreadCanShrinkTransferredBytes",
        "MemoryTest.LargeAlignedObjectsTransferAcrossThreads",
        "MemoryTest.LargeDynamicAlignmentTransfersAcrossThreads",
    ),
    "fixed_scheduler_tests": (
        "MainThreadDispatcher.SimultaneousProducersRetainTheirStackTasks",
        "MainThreadDispatcher.WakeBeforeWaitRemainsObservable",
        "FixedSchedulerTest.LowRateIdleWaitStillServicesTheOuterLoop",
    ),
}
THREAD_REPORT = re.compile(
    r"\b(?:WARNING|SUMMARY|FATAL|ERROR): ThreadSanitizer\b|ThreadSanitizer:DEADLYSIGNAL"
)


def plan(queue, no_assets, *, tsan=False, with_http=False):
    sites = []
    targets = defaultdict(set)
    if tsan:
        for target, cases in THREAD_CONTROLS.items():
            targets[target].update(cases)
    for site in queue:
        if tsan and site["scope"] != "production":
            continue
        path = site["file"].removeprefix("source/")
        for signal in site["signals"]:
            if tsan:
                if signal["category"] != "concurrency":
                    continue
                route = (
                    THREAD_ROUTES.get(path)
                    if signal["check"] == "asterbound-async-capture"
                    else None
                )
            else:
                if signal["priority"] != "P0":
                    continue
                route = ROUTES.get(signal["check"], {}).get(path)
            row = {
                "file": site["file"],
                "line": site["line"],
                "column": site["column"],
                "check": signal["check"],
                "id": signal["id"],
                "status": "unmapped",
            }
            sites.append(row)
            if tsan and not route and signal["check"] == "asterbound-async-capture":
                row["status"] = "manual-review"
            if route:
                target, *cases = route
                row.update(target=target, cases=cases)
                if (no_assets and target in ASSET_TARGETS) or (
                    tsan and path == "frontend/StarHttpClient.cpp" and not with_http
                ):
                    row["status"] = "not-selected"
                else:
                    row["status"] = "pending"
                    targets[target].update(cases)
    return sites, targets


def results(data, cases):
    actual = {}
    for suite in data["testsuites"]:
        for case in suite["testsuite"]:
            key = suite["name"] + "." + case["name"]
            if key in actual or key not in cases:
                raise ValueError(f"Unexpected or duplicate case: {key}")
            if case.get("failures"):
                actual[key] = "failed"
            elif case["status"] != "RUN" or case["result"] != "COMPLETED":
                actual[key] = "skipped"
            else:
                actual[key] = "passed"
    for key in cases - actual.keys():
        actual[key] = "missing"
    return actual


def verify_binary(binary, tsan):
    symbols = subprocess.check_output(["nm", "-D", str(binary)], text=True)
    if tsan:
        if (
            "__tsan_init" not in symbols
            or "__tsan_func_entry" not in symbols
            or "__asan_init" in symbols
        ):
            raise ValueError(
                f"{binary}: expected an independent ThreadSanitizer binary"
            )
    elif (
        "__asan_init" not in symbols
        or "__ubsan_handle_" not in symbols
        or "__tsan_init" in symbols
    ):
        raise ValueError(f"{binary}: expected both ASan and UBSan runtime symbols")
    with binary.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def run(binary, cases, assets, out, timeout, *, tsan):
    target = binary.name
    directory = out / target
    directory.mkdir()
    evidence = {"binary": str(binary), "sha256": verify_binary(binary, tsan)}
    log = directory / "output.log"
    report = directory / "results.json"
    env = {
        k: v
        for k, v in os.environ.items()
        if not k.startswith("GTEST_")
        and k
        not in (
            "LD_PRELOAD",
            "LD_LIBRARY_PATH",
            "ASAN_OPTIONS",
            "UBSAN_OPTIONS",
            "TSAN_OPTIONS",
            "LSAN_OPTIONS",
        )
    }
    if tsan:
        env["TSAN_OPTIONS"] = "halt_on_error=1:exitcode=66"
    else:
        env.update(
            ASAN_OPTIONS="detect_leaks=1:halt_on_error=1",
            UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1",
        )
    cmd = [
        str(binary),
        "--gtest_filter=" + ":".join(sorted(cases)),
        "--gtest_output=json:" + str(report),
    ]
    if target in ASSET_TARGETS:
        boot = directory / "sbinit.config"
        for name in ("storage", "logs"):
            (directory / name).mkdir()
        bundles = [
            str(ROOT / "assets" / name)
            for name in ("asterbound", "asterbound-compat", "asterbound-legacy")
        ]
        boot.write_text(
            json.dumps(
                {
                    "assetSources": [str(assets), *bundles],
                    "storageDirectory": str(directory / "storage"),
                    "logDirectory": str(directory / "logs"),
                }
            )
        )
        cmd.extend(["-bootconfig", str(boot)])
    if target == "frontend_tests":
        cmd = [
            sys.executable,
            str(ROOT / "scripts/ci/linux/with-test-display.py"),
            *cmd,
        ]
    with log.open("wb") as stream:
        process = subprocess.Popen(
            cmd,
            cwd=directory,
            stdout=stream,
            stderr=subprocess.STDOUT,
            start_new_session=True,
            env=env,
        )
        try:
            evidence["exit"] = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, 9)
            process.wait()
            evidence["exit"] = "timeout"
    diagnostic = THREAD_REPORT if tsan else SANITIZER
    with log.open(errors="replace") as stream:
        evidence["sanitizer"] = [
            line.strip()[:500] for line in stream if diagnostic.search(line)
        ]
    data = json.loads(report.read_text()) if report.exists() else {"testsuites": []}
    evidence["cases"] = results(data, cases)
    evidence["status"] = (
        "sanitizer"
        if evidence["sanitizer"]
        else "failed"
        if evidence["exit"] or any(v != "passed" for v in evidence["cases"].values())
        else "passed"
    )
    return evidence


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin-dir", required=True, type=Path)
    parser.add_argument(
        "--tsan",
        action="store_true",
        help="select concurrency regressions instead of ASan/UBSan P0 tests",
    )
    parser.add_argument(
        "--with-http",
        action="store_true",
        help="include GUI-build Lua HTTP cancellation in the TSan asset run",
    )
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument(
        "--assets", type=Path, help="Starbound assets directory containing packed.pak"
    )
    group.add_argument(
        "--no-assets", action="store_true", help="only core, logic and TCP tests"
    )
    parser.add_argument("--timeout", type=int, default=900, help="seconds per binary")
    args = parser.parse_args()
    if args.with_http and not (args.tsan and args.assets):
        parser.error("--with-http requires --tsan and --assets")
    binaries = args.bin_dir.resolve()
    assets = args.assets.resolve() / "packed.pak" if args.assets else None
    if assets and not assets.is_file():
        parser.error(f"No packed.pak at {assets}")
    if args.timeout < 1:
        parser.error("timeout must be positive")
    os.chdir(ROOT)
    queue = BUILD / "triage.json"
    data = json.loads(queue.read_text())
    if not data["full"]:
        parser.error("Regenerate the full review queue before selecting tests")
    load_reports(False)
    if any(
        (BUILD / name).stat().st_mtime_ns > queue.stat().st_mtime_ns
        for name in REPORTS.values()
    ):
        parser.error("Reports changed; rerun diagnostic_triage.py")
    sites, targets = plan(
        data["sites"], args.no_assets, tsan=args.tsan, with_http=args.with_http
    )
    if not targets:
        parser.error("No mapped tests selected")
    prefix = "tsan-triage." if args.tsan else "sanitizer-triage."
    out = Path(tempfile.mkdtemp(prefix=prefix, dir=BUILD))
    print(f"Evidence: {out}", flush=True)
    runs = {}
    for target, cases in sorted(targets.items()):
        evidence = run(
            binaries / target, cases, assets, out, args.timeout, tsan=args.tsan
        )
        runs[target] = evidence
        print(
            target,
            evidence["status"],
            dict(Counter(evidence["cases"].values())),
            flush=True,
        )
        for row in sites:
            if row["status"] == "pending" and row["target"] == target:
                outcomes = {evidence["cases"][case] for case in row["cases"]}
                if evidence["status"] == "sanitizer":
                    row["status"] = "sanitizer-in-process"
                elif outcomes != {"passed"}:
                    row["status"] = "failed" if "failed" in outcomes else "incomplete"
                else:
                    row["status"] = (
                        "passed" if not evidence["exit"] else "process-failed"
                    )
    summary = {
        "sanitizer": "thread" if args.tsan else "address,undefined",
        "controls": THREAD_CONTROLS if args.tsan else {},
        "sites": sites,
        "runs": runs,
        "assets": str(assets) if assets else None,
        "scope": "related tests only; no source line coverage measured",
    }
    (out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print("Related signals:", dict(Counter(item["status"] for item in sites)))
    if any(run["status"] != "passed" for run in runs.values()) or any(
        item["status"] not in ("passed", "not-selected", "manual-review")
        for item in sites
    ):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
