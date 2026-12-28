#!/usr/bin/env python3
"""Compare move diagnostics by location-independent source context and multiplicity."""

import argparse
import hashlib
import json
from collections import Counter
from functools import cache
from pathlib import Path

BASELINE = Path(__file__).with_name('moves.baseline')
ROOT = BASELINE.resolve().parents[2]


@cache
def lines(path):
    return path.read_text().splitlines()


def context(location):
    path = Path(location['file']).resolve()
    line = location['line']
    if line < 1:
        raise ValueError('invalid diagnostic location')
    return f'{path.relative_to(ROOT)}:{lines(path)[line - 1].strip()}'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--update', action='store_true')
    args = parser.parse_args()
    report = json.loads(Path('build/lint.json').read_text())
    if (not report['completed'] or report['interrupted'] or report['unsaved']
            or report['failedTus'] or not report['checkedTus'] or report['exitCode'] not in (0, 1)
            or any(item['compilerError'] for item in report['findings'])):
        raise SystemExit('Incomplete module analysis or compiler errors; see build/lint.json')

    database = json.loads(Path('build/clangd/compile_commands.json').read_text())
    units = {Path(entry['file']) for entry in database}
    local = {path.relative_to(ROOT) for path in units if path.is_relative_to(ROOT / 'source')}
    required = {path for path in local if path.suffix in ('.cpp', '.cppm')
                and not path.is_relative_to('source/extern')
                and not path.is_relative_to('source/application/discord')}
    if (not all(any(path.is_relative_to(f'source/{area}') for path in required)
                for area in ('core', 'game', 'test', 'benchmark'))
            or report['checkedTus'] < len(required)):
        raise SystemExit('Incomplete IDE database or analysis coverage')

    current = Counter()
    locations = {}
    for item in report['findings']:
        if item['check'] != 'bugprone-use-after-move':
            continue
        sites = [context(item), *(context(note) for note in item['notes'])]
        digest = hashlib.sha256('\n'.join(sites).encode()).hexdigest()[:16]
        path = Path(item['file']).resolve().relative_to(ROOT)
        key = f"{path}\t{item['message']}\t{digest}"
        current[key] += 1
        locations[key] = f"{path}:{item['line']}:{item['column']}: {item['message']}"

    print(f"{report['checkedTus']} translation units, {current.total()} move diagnostics")
    if args.update:
        BASELINE.write_text(''.join(key + '\n' for key in sorted(current.elements())))
        return
    known = Counter(BASELINE.read_text().splitlines())
    for key, count in (current - known).items():
        print(f'{locations[key]} (+{count})')
    print(f'{(current - known).total()} new, {(known - current).total()} resolved')
    if current != known:
        raise SystemExit('Review move baseline changes; see doc/development.md')


if __name__ == '__main__':
    main()
