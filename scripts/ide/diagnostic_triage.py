#!/usr/bin/env python3
"""Join native, analyzer and flow reports without rerunning or relaxing their gates."""

import argparse
import hashlib
import json
import os
from collections import Counter
from pathlib import Path

import flow_gate
import lint_artifact as artifact
import lint_report as native
from native_inputs import DATABASE, database_inputs, inputs_digest

ROOT = native.ROOT
BUILD = ROOT / 'build'
REPORTS = {'native': 'lint.json', 'analyzer': 'analyzer-gate.json', 'flow': 'flows.json'}
CATEGORIES = {
    'asterbound-unchecked-expected': 'result-state',
    'asterbound-reentrant-borrow': 'lifetime',
    'asterbound-async-capture': 'concurrency',
    'asterbound-allocator-family-escape': 'concurrency',
    'asterbound-wire-narrowing': 'wire',
    'asterbound-fast-math': 'numeric',
    'asterbound-lua-stack': 'lua-stack',
    'asterbound-json-copy': 'copy',
}


def classify(engine, item):
    check = item['check']
    category = CATEGORIES.get(check) or native.category(check, item) or (
        'correctness' if engine == 'analyzer' or native.severity(check) == 'error' else 'maintainability')
    area = item.get('unit', item['file']).split('/')[1]
    if area in ('test', 'benchmark'):
        return area, category, 'P3'
    if engine == 'analyzer' or native.severity(check) == 'error' or (engine == 'flow' and flow_gate.blocking(item)):
        return 'production', category, 'P0'
    if category in ('concurrency', 'lifetime', 'wire', 'lua-stack', 'result-state', 'ownership', 'numeric', 'move'):
        return 'production', category, 'P1'
    return 'production', category, 'P2'


def normalize(location):
    path = ROOT / location['file']
    return dict(location, file=str(path.relative_to(ROOT)) if path.is_relative_to(ROOT) else str(path))


def collect(reports):
    # A review site is one source expression. Keep individual paths, targets and
    # multiplicities in the inventory even when multiple tools flag that site.
    groups = {}
    counts = Counter()
    for engine, report in reports.items():
        for raw in report['findings']:
            item = normalize(raw)
            item['check'] = item['check'] or 'clang-diagnostic'
            notes = [dict(n, file=str(ROOT / n['file'])) for n in item.get('notes', [])]
            fingerprint = native.fingerprint(dict(item, file=str(ROOT / item['file']), notes=notes))
            scope, category, priority = classify(engine, item)
            identity = [engine, item['check'], item.get('unit'), item.get('target'), fingerprint]
            key = hashlib.sha256(json.dumps(identity).encode()).hexdigest()[:24]
            counts[key] += 1
            site = (scope, item['file'], item['line'], item['column'])
            if site not in groups:
                groups[site] = dict(scope=scope, file=item['file'], line=item['line'], column=item['column'],
                                    subsystem=native.subsystem(item['file']), priority=priority, signals={})
            group = groups[site]
            group['priority'] = min(group['priority'], priority)
            signal = group['signals'].setdefault(key, dict(id=key, engine=engine, category=category, priority=priority,
                check=item['check'], message=item['message'], target=item.get('target'), count=0))
            signal['count'] += 1
    queue = sorted(groups.values(), key=lambda x: (x['priority'], -len(x['signals']), x['file'], x['line'], x['column']))
    for group in queue:
        group['signals'] = sorted(group['signals'].values(), key=lambda signal: (signal['priority'], signal['id']))
    return queue, counts


def compare(counts, prior, full):
    if prior is None:
        return {'added': None, 'resolved': None}
    return {'added': counts - prior, 'resolved': prior - counts if full else None}


def load_reports(partial):
    paths = {name: BUILD / file for name, file in REPORTS.items()}
    if partial and not any(p.exists() for p in paths.values()):
        return None
    reports = {name: json.loads(p.read_text()) for name, p in paths.items()}
    lint = reports['native']
    units = set(lint['units'])
    native.validate(lint, len(units))
    if any(set(r['units']) != units for r in reports.values()):
        raise SystemExit('Diagnostic scopes differ; rerun all three gates with the same base')
    sources = {ROOT / unit for unit in units}
    _, required = database_inputs()
    if not sources <= required or lint['inputs'] != inputs_digest(sources):
        raise SystemExit('Stale native inputs; regenerate the reports')
    if not partial and (not lint['full'] or required != sources):
        raise SystemExit('Full triage requires complete native coverage')
    newest = max(p.stat().st_mtime_ns for p in (DATABASE, ROOT / '.clang-tidy', ROOT / 'clice.toml', *sources))
    if any(p.stat().st_mtime_ns < newest for p in paths.values()):
        raise SystemExit('Stale reports: native inputs changed after analysis')
    return reports


def policy(reports):
    digest = hashlib.sha256(Path(__file__).read_bytes())
    digest.update(flow_gate.config().encode())
    for name in ('clice.toml', 'flake.nix', 'scripts/ide/check-native.py', 'scripts/ide/native_inputs.py', 'scripts/ide/lint.sh'):
        digest.update((ROOT / name).read_bytes())
    for name in ('flow', 'analyzer'):
        digest.update(json.dumps(reports[name]['checks']).encode())
    return digest.hexdigest()


def baseline(data, config):
    if not isinstance(data, dict) or data.get('config') != config:
        return None
    rows = data.get('counts')
    if not isinstance(rows, dict) or any(type(n) is not int or n <= 0 for n in rows.values()):
        return None
    return Counter(rows)


def trusted(config):
    try:
        payload = json.loads(artifact.DOWNLOAD.read_text())
        if payload['origin'] == json.loads(artifact.SOURCE.read_text()):
            return baseline(payload['triage'], config)
    except (OSError, KeyError, TypeError, ValueError):
        return None
    return None


def main():
    os.chdir(ROOT)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--partial', action='store_true')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--ci', action='store_true')
    mode.add_argument('--baseline', type=Path)
    args = parser.parse_args()
    summary = BUILD / 'triage.md'
    output = BUILD / 'triage.json'
    snapshot = BUILD / 'triage-inventory.json'
    summary.unlink(missing_ok=True)
    output.unlink(missing_ok=True)
    reports = load_reports(args.partial)
    if not reports:
        summary.write_text('No affected native inputs.\n')
        return
    config = policy(reports)
    prior = trusted(config) if args.ci else None
    if args.baseline:
        prior = baseline(json.loads(args.baseline.read_text()), config)
        if prior is None:
            raise SystemExit('Invalid or incompatible triage baseline')
    queue, counts = collect(reports)
    delta = compare(counts, prior, not args.partial)
    stats = Counter(row['priority'] for row in queue)
    data = {'full': not args.partial, 'units': len(reports['native']['units']), 'raw': counts.total(),
            'priorities': stats, 'changes': delta, 'sites': queue}
    output.write_text(json.dumps(data, indent=2) + '\n')
    lines = ['## Native review queue', '', f"{counts.total()} findings; {len(queue)} distinct source sites.", '']
    for priority in ('P0', 'P1', 'P2', 'P3'):
        lines.append(f'- {priority}: {stats[priority]} sites')
    for name, rows in delta.items():
        lines.append(f"- {name} findings: {rows.total() if rows is not None else '—'}")
    lines.extend(['', '### First production sites', ''])
    for row in queue[:15]:
        if row['scope'] == 'production':
            lines.append(f"- {row['priority']} `{row['file']}:{row['line']}` — {row['signals'][0]['check']}")
    summary.write_text('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    if not args.partial:
        inventory = {'config': config, 'counts': counts}
        snapshot.write_text(json.dumps(inventory, sort_keys=True) + '\n')
        if args.ci and os.environ.get('GITHUB_EVENT_NAME') in ('schedule', 'workflow_dispatch'):
            payload = json.loads(artifact.EXPORT.read_text())
            payload['triage'] = inventory
            artifact.EXPORT.write_text(json.dumps(payload, sort_keys=True) + '\n')


if __name__ == '__main__':
    main()
