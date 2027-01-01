#!/usr/bin/env python3
"""Rank CopyProf destruction stacks from symbolized logs against full native diagnostics."""

import argparse
import json
import re
from collections import Counter, defaultdict
from pathlib import Path

from diagnostic_triage import collect, load_reports

HEADER = re.compile(r'\[copyprof\] Destroyed unnecessary copy amounting to (\d+) bytes:')
FRAME = re.compile(r'^\s*#(\d+)\s+0x[\da-fA-F]+(?: in (.*))?')
LOCATION = re.compile(r'(?:^|/)(source/[^:\s]+):(\d+)(?::\d+)?(?:\s|$)')
CHECKS = {'performance-unnecessary-copy-initialization', 'performance-unnecessary-value-param',
          'performance-move-constructor-init', 'asterbound-json-copy'}


def events(lines):
    size = None
    for number, line in enumerate(lines, 1):
        if size is not None:
            frame = FRAME.match(line)
            if frame:
                if int(frame[1]) != depth:
                    raise ValueError(f'Interleaved or incomplete stack at line {number}')
                depth += 1
                if depth == 1:
                    symbol = (frame[2] or '').split(' /', 1)[0] or '<unknown>'
                location = LOCATION.search(line)
                if location:
                    stack.append(f'{location[1]}:{location[2]}')
                continue
            if not depth:
                raise ValueError(f'Missing CopyProf stack after line {start}')
            yield size, symbol, tuple(stack), start
            size = None
        if '[copyprof]' in line:
            header = HEADER.search(line)
            if not header:
                raise ValueError(f'Unexpected CopyProf output at line {number}: {line.strip()}')
            size, start, depth, stack = int(header[1]), number, 0, []
    if size is not None:
        if not depth:
            raise ValueError(f'Missing CopyProf stack after line {start}')
        yield size, symbol, tuple(stack), start


def summarize(logs, sites):
    index = defaultdict(list)
    files = defaultdict(set)
    for site in sites:
        if site['scope'] != 'production':
            continue
        for signal in site['signals']:
            if signal['check'] in CHECKS or signal['category'] == 'copy':
                key = f"{site['file']}:{site['line']}"
                index[key].append(dict(id=signal['id'], check=signal['check'], column=site['column']))
                files[site['file']].add(key)

    groups = {}
    counts = Counter()
    for name, lines in logs:
        if name in counts:
            raise ValueError(f'Duplicate log: {name}')
        counts[name] = 0
        for size, symbol, stack, line in events(lines):
            counts[name] += 1
            key = symbol, stack
            if key not in groups:
                hits = sorted(index.keys() & set(stack))
                related = sorted({loc for frame in stack for loc in files.get(frame.rsplit(':', 1)[0], ())} - set(hits))
                groups[key] = dict(symbol=symbol, stack=stack, reports=0, bytes=0, peak=0,
                                   same_line=hits, same_file_only=related, samples={})
            row = groups[key]
            row['reports'] += 1
            row['bytes'] += size
            row['peak'] = max(row['peak'], size)
            if name not in row['samples']:
                row['samples'][name] = dict(line=line, reports=0, bytes=0)
            sample = row['samples'][name]
            sample['reports'] += 1
            sample['bytes'] += size

    ranked = sorted(groups.values(), key=lambda r: (-r['bytes'], -r['reports'], r['symbol'], r['stack']))
    return dict(logs=counts, reports=counts.total(), bytes=sum(r['bytes'] for r in ranked),
                no_project_frame=sum(r['reports'] for r in ranked if not r['stack']),
                diagnostics=index, hotspots=ranked)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', nargs='+', type=Path)
    args = parser.parse_args()
    reports = load_reports(False)
    sites, _ = collect(reports)

    def streams():
        for path in args.logs:
            with path.open(errors='replace') as stream:
                yield str(path.resolve()), stream

    result = summarize(streams(), sites)
    result['inputs'] = reports['native']['inputs']
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
