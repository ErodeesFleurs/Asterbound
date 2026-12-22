#!@python@
"""Run packaged game_tests with a private runtime per executable, suite or case."""

import argparse
import asyncio
import hashlib
import json
import os
import re
import signal
import sys
import tempfile
from pathlib import Path
from urllib.parse import quote

GAME_TESTS = "@gameTests@"
BUNDLED_ASSETS = (
    "@bundledAssets@/asterbound",
    "@bundledAssets@/asterbound-compat",
    "@bundledAssets@/asterbound-legacy",
)


def announce(message):
    print(message, flush=True)


def duration(value):
    match = re.fullmatch(r"([0-9]+(?:\.[0-9]+)?)([smhd]?)", value)
    if not match:
        raise ValueError(
            "ASTERBOUND_TEST_TIMEOUT must be a nonnegative duration (s/m/h/d)"
        )
    return float(match[1]) * {"": 1, "s": 1, "m": 60, "h": 3600, "d": 86400}[match[2]]


async def stop_group(process):
    # Every child starts its own session. Never signal the caller's process
    # group, and also clean up descendants when the direct child exits first.
    try:
        os.killpg(process.pid, signal.SIGTERM)
    except ProcessLookupError:
        await process.wait()
        return
    try:
        await asyncio.wait_for(process.wait(), 2)
    except TimeoutError:
        pass
    # The leader may have exited while a grandchild still owns its pipes.
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    await process.wait()


async def run_process(arguments, log_path, timeout, environment, stream=False):
    process = None
    with log_path.open("wb") as log:
        try:
            # Shield spawning so a signal in create_subprocess_exec cannot lose
            # the handle to a child that has already been forked.
            spawning = asyncio.create_task(
                asyncio.create_subprocess_exec(
                    GAME_TESTS,
                    *arguments,
                    stdout=asyncio.subprocess.PIPE if stream else log,
                    stderr=asyncio.subprocess.STDOUT,
                    env=environment,
                    start_new_session=True,
                )
            )
            try:
                process = await asyncio.shield(spawning)
            except asyncio.CancelledError:
                process = await spawning
                raise

            async def finish():
                if stream and process.stdout is not None:
                    while chunk := await process.stdout.read(65536):
                        log.write(chunk)
                        log.flush()
                        sys.stdout.buffer.write(chunk)
                        sys.stdout.buffer.flush()
                return await process.wait()

            try:
                status = (
                    await asyncio.wait_for(finish(), timeout)
                    if timeout
                    else await finish()
                )
                return status if status >= 0 else 128 - status
            except TimeoutError:
                return 124
        except OSError as error:
            log.write(f"asterbound: could not run game_tests: {error}\n".encode())
            if stream:
                announce(f"asterbound: could not run game_tests: {error}")
            return 127
        finally:
            if process is not None:
                await stop_group(process)


def runtime(directory, vanilla):
    directory.mkdir(parents=True, exist_ok=True)
    for name in ("storage", "logs", "tmp"):
        (directory / name).mkdir(exist_ok=True)
    boot = directory / "sbinit.config"
    boot.write_text(
        json.dumps(
            {
                "assetSources": [str(vanilla), *BUNDLED_ASSETS],
                "storageDirectory": str(directory / "storage"),
                "logDirectory": str(directory / "logs"),
            },
            indent=2,
        )
        + "\n"
    )
    # Native POSIX runner only; do not pass POSIX TEMP paths to Wine. Keep
    # HOME/XDG intact so the real configuration inputs do not change. Star's
    # native File helpers still use P_tmpdir (unique entropy-seeded names).
    temporary = str(directory / "tmp")
    environment = dict(os.environ, TMPDIR=temporary, TMP=temporary, TEMP=temporary)
    return boot, environment


def discover(report, mode, include_disabled):
    # Let GoogleTest apply its own filter (including exclusions, flag files and
    # parameterized names). Only exact selected names are sent to each worker.
    groups = {}
    for suite in report["testsuites"]:
        for case in suite["testsuite"]:
            name = f"{suite['name']}.{case['name']}"
            if not include_disabled and re.search(r"(^|[./])DISABLED_", name):
                continue
            key = suite["name"] if mode == "grouped" else name
            groups.setdefault(key, []).append(name)
    if not groups:
        raise ValueError("no enabled tests matched the GoogleTest filter")
    return groups


async def run_tests(out, vanilla, mode, arguments, timeout, jobs):
    async def launch(name, extra, stream=False):
        directory = out / name
        boot, environment = runtime(directory, vanilla)
        report = directory / "results.json"
        status = await run_process(
            ["-bootconfig", str(boot), *arguments, *extra, "--gtest_output=json:" + str(report)],
            directory / "output.log",
            timeout,
            environment,
            stream=stream,
        )
        return status, report

    if mode == "fast" or "--gtest_list_tests" in arguments:
        status, report = await launch("game_tests", [], stream=True)
        if not status and "--gtest_list_tests" not in arguments and not json.loads(report.read_text())["tests"]:
            raise ValueError("no tests matched the GoogleTest filter")
        return status

    status, report = await launch("discovery", ["--gtest_list_tests"])
    if status:
        announce(f"asterbound: discovery failed ({status}); see {report.parent}/output.log")
        return status
    include_disabled = (
        os.environ.get("GTEST_ALSO_RUN_DISABLED_TESTS", "0") != "0"
        or "--gtest_also_run_disabled_tests" in arguments
    )
    groups = discover(json.loads(report.read_text()), mode, include_disabled)
    (out / "cases.list").write_text(
        "".join(case + "\n" for group in groups.values() for case in group)
    )
    pending = iter(enumerate(groups.items(), 1))
    results = dict.fromkeys(groups)

    async def worker():
        for index, (key, cases) in pending:
            label = f"[{index}/{len(groups)}] {key}"
            announce(f"asterbound: start {label}")
            status, report = await launch(
                "tests/" + quote(key, safe="._-"), ["--gtest_filter=" + ":".join(cases)]
            )
            if not status:
                actual = [
                    f"{suite['name']}.{case['name']}"
                    for suite in json.loads(report.read_text())["testsuites"]
                    for case in suite["testsuite"]
                    if case["status"] == "RUN"
                ]
                if sorted(actual) != sorted(cases):
                    announce(f"asterbound: {key} did not run exactly the discovered tests")
                    status = 1
            results[key] = status
            announce(f"asterbound: end   {label}: {verdict(status)}")

    workers = [asyncio.create_task(worker()) for _ in range(min(jobs, len(groups)))]
    try:
        await asyncio.gather(*workers)
    finally:
        for task in workers:
            task.cancel()
        await asyncio.gather(*workers, return_exceptions=True)
        (out / "cases.txt").write_text(
            "".join(f"{key} {verdict(status)}\n" for key, status in results.items())
        )
    failed = sum(status != 0 for status in results.values())
    announce(f"asterbound: {len(groups)} runs, {failed} failed")
    return int(failed != 0)


def verdict(status):
    if status is None:
        return "interrupted/not run"
    if status == 124:
        return "timeout"
    return f"fail (exit {status})" if status else "pass"


async def main(arguments):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    modes = ("fast", "grouped", "isolated")
    parser.add_argument(
        "--mode",
        choices=modes,
        type=str.lower,
        help="one process per executable, GoogleTest suite or test case",
    )
    options, arguments = parser.parse_known_args(arguments)
    mode = options.mode or (os.environ.get("ASTERBOUND_TEST_MODE") or "grouped").lower()
    if mode not in modes:
        raise ValueError(f"invalid ASTERBOUND_TEST_MODE: {mode}")
    if any(arg.split("=", 1)[0] == "-bootconfig" for arg in arguments):
        raise ValueError("the runner owns -bootconfig")
    if mode != "fast" and {"GTEST_TOTAL_SHARDS", "GTEST_SHARD_INDEX"} & os.environ.keys():
        raise ValueError("use --mode fast for GoogleTest sharding")
    timeout = duration(os.environ.get("ASTERBOUND_TEST_TIMEOUT") or "300")
    jobs = int(os.environ.get("ASTERBOUND_TEST_JOBS") or "1")
    if jobs < 1:
        raise ValueError("ASTERBOUND_TEST_JOBS must be a positive integer")
    data = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
    root = Path(os.environ.get("ASTERBOUND_RUNTIME_DIR") or data / "asterbound")
    assets = Path(os.environ.get("ASTERBOUND_ASSETS") or root / "assets").absolute()
    if not assets.is_dir():
        raise ValueError(f"point ASTERBOUND_ASSETS at a Starbound assets directory, not {assets}")
    vanilla = assets / "packed.pak" if (assets / "packed.pak").is_file() else assets
    reports = Path(os.environ.get("ASTERBOUND_TEST_OUT") or "game-tests-report").absolute()
    reports.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix="run-", dir=reports))
    identity = str(vanilla)
    if vanilla.is_file():
        with vanilla.open("rb") as pak:
            identity += f" ({hashlib.file_digest(pak, 'sha256').hexdigest()[:16]}…)"
    header = (
        f"mode: {mode}\nassets: {identity}\nreport: {out}\n"
        f"arguments: {' '.join(arguments)}\ntimeout: {timeout:g}s per process\n"
    )
    announce(header.rstrip())
    try:
        status = await run_tests(out, vanilla, mode, arguments, timeout, jobs)
        return status
    except asyncio.CancelledError:
        status = 128 + interrupted_signal
        raise
    except (OSError, ValueError):
        status = 2
        raise
    finally:
        (out / "summary.txt").write_text(header + f"exit status: {status}\n")
        announce(f"asterbound: {verdict(status)}; summary in {out / 'summary.txt'}")


interrupted_signal = 0


async def entry(arguments):
    loop = asyncio.get_running_loop()
    task = asyncio.current_task()

    def interrupt(signum):
        global interrupted_signal
        if not interrupted_signal:
            interrupted_signal = signum
            if task is not None:
                task.cancel()

    for signum in (signal.SIGINT, signal.SIGTERM):
        loop.add_signal_handler(signum, interrupt, signum)
    try:
        return await main(arguments)
    except asyncio.CancelledError:
        return 128 + interrupted_signal


if __name__ == "__main__":
    try:
        sys.exit(asyncio.run(entry(sys.argv[1:])))
    except (OSError, ValueError) as error:
        print(f"asterbound: {error}", file=sys.stderr, flush=True)
        sys.exit(2)
