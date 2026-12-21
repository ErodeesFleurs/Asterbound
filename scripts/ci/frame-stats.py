#!/usr/bin/env python3
"""Summarize one continuous Asterbound CPU/Vulkan diagnostic capture."""

import argparse
import json
import statistics
from collections import defaultdict
from pathlib import Path


def summarize(samples):
    samples.sort()
    n = len(samples)
    return {
        "count": n,
        **{f"p{p}": samples[(n * p - 1) // 100] for p in (50, 95, 99)},
        "max": samples[-1],
    }


def report(lines):
    series = defaultdict(list)
    swaps = []
    updates = 0
    for line in lines:
        if line.startswith("vk-swapchain "):
            swaps.append(line.strip())
            continue
        if not line.startswith(("cpu-frame ", "vk-frame ")):
            continue
        for field in line.split()[2:]:
            name, sep, raw = field.partition("=")
            if not sep:
                continue
            value = float(raw)
            if name == "updates":
                updates += int(value)
            elif value >= 0 and (
                name.endswith(("_ms", "_us")) or name in ("allocated", "blocks", "spills")
            ):
                series[name].append(value)
    result = {name: summarize(samples) for name, samples in series.items()}
    intervals = series.get("interval_us")
    if intervals and intervals[-1] > 0:
        result["updates"] = updates
        result["fps"] = 1_000_000 / statistics.fmean(intervals)
        if len(intervals) >= 100:
            tail = (len(intervals) + 99) // 100
            result["one_percent_low_fps"] = 1_000_000 / statistics.fmean(intervals[-tail:])
    if swaps:
        result["swapchains"] = swaps
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    args = parser.parse_args()
    with args.capture.open(errors="replace") as stream:
        stats = report(stream)
    if not stats:
        parser.error("no frame statistics in capture")
    print(json.dumps(stats, indent=2))
