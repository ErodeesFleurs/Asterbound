"""Native diagnostics: per-check multisets, severity policy and CI summary."""

import hashlib
import re
from collections import Counter, defaultdict
from functools import cache
from pathlib import Path

import lint_artifact

ROOT = Path(__file__).resolve().parents[2]
BASELINES = ROOT / 'build/lint-baselines'
MOVE_CHECK = 'bugprone-use-after-move'


def baseline_files():
    # Keep the existing move gate reproducible on a clean CI checkout.
    moves = ROOT / 'scripts/ide/moves.baseline'
    files = {MOVE_CHECK: moves} if moves.is_file() else {}
    files.update((p.stem, p) for p in BASELINES.glob('*.tsv') if p.stem != MOVE_CHECK)
    return files


ERRORS = {
    'bugprone-use-after-move', 'bugprone-dangling-handle', 'bugprone-unused-raii',
    'bugprone-incorrect-enable-shared-from-this', 'bugprone-undefined-memory-manipulation',
    'bugprone-shared-ptr-array-mismatch', 'bugprone-unique-ptr-array-mismatch',
    'bugprone-infinite-loop', 'bugprone-inaccurate-erase',
    'bugprone-capturing-this-in-member-variable',
    'cppcoreguidelines-avoid-capturing-lambda-coroutines',
    'bugprone-misplaced-pointer-arithmetic-in-alloc', 'bugprone-suspicious-memset-usage',
    'bugprone-optional-value-conversion', 'bugprone-chained-comparison',
    'bugprone-suspicious-semicolon',
}
NUMERIC = {
    'bugprone-narrowing-conversions', 'bugprone-integer-division',
    'bugprone-implicit-widening-of-multiplication-result', 'bugprone-too-small-loop-variable',
    'bugprone-misplaced-widening-cast',
}


def severity(check):
    if check in ERRORS:
        return 'error'
    if check.startswith('readability-') or check == 'bugprone-branch-clone':
        return 'advice'
    return 'warning'


def validate(report, expected):
    for item in report['findings']:
        if item['check'] == 'clang-tidy-config':
            raise SystemExit(f"Invalid clang-tidy configuration: {item['message']}")
    if (not report['completed'] or report['interrupted'] or report['unsaved']
            or report['failedTus'] or not expected or report['checkedTus'] < expected
            or report['exitCode'] not in (0, 1)
            or any(item['compilerError'] or item['error'] for item in report['findings'])):
        raise SystemExit('Incomplete module analysis or errors; see build/lint.json')


@cache
def lines(path):
    return path.read_text().splitlines()


def context(location):
    path = Path(location['file'])
    line = location['line']
    if not path.is_relative_to(ROOT / 'source') or line < 1:
        # System-header notes and built-in macros vary between Nix stores.
        return None
    return f'{path.relative_to(ROOT)}:{lines(path)[line - 1].strip()}'


def fingerprint(item):
    path = Path(item['file']).relative_to(ROOT)
    site = context(item)
    if site is None:
        raise ValueError(f'Missing first-party diagnostic context: {path}')
    sites = [site, *filter(None, map(context, item['notes']))]
    digest = hashlib.sha256('\n'.join(sites).encode()).hexdigest()[:16]
    message = ' '.join(item['message'].replace(str(ROOT) + '/', '').split())
    # Clang embeds locations in anonymous lambda types.
    message = re.sub(r'(source/[^\s:]+):\d+:\d+', r'\1', message)
    return f'{path}\t{message}\t{digest}'


def groups(report):
    counts = defaultdict(Counter)
    locations = {}
    for item in report['findings']:
        check = item['check'] or 'clang-diagnostic'
        if not re.fullmatch('[a-zA-Z0-9_.-]+', check):
            raise ValueError(f'Unexpected check name: {check!r}')
        key = fingerprint(item)
        counts[check][key] += 1
        locations[check, key] = item
    return counts, locations


def refresh(report, checks):
    counts, _ = groups(report)
    known = baseline_files().keys()
    unknown = set(checks) - known - counts.keys()
    if unknown:
        raise SystemExit(f'No findings or baseline for {sorted(unknown)}')
    for check in sorted(set(checks)):
        target = (ROOT / 'scripts/ide/moves.baseline' if check == MOVE_CHECK
                  else BASELINES / f'{check}.tsv')
        if counts[check]:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(''.join(key + '\n' for key in sorted(counts[check].elements())))
        else:
            target.unlink(missing_ok=True)
        print(f'{check}: {counts[check].total()} reviewed sites')


def category(check, item):
    if check in NUMERIC:
        return 'numeric'
    if 'smartptr' in check or 'shared' in check or 'unique-ptr' in check:
        return 'ownership'
    if check.startswith(('performance-', 'clang-diagnostic-')) and 'move' in check:
        return 'move'
    if check.startswith('performance-'):
        # A binding can take both a shared owner and an unrelated String on one line.
        if re.search(r'\b(shared_ptr|weak_ptr|RefPtr|unique_ptr)\b', item['message']):
            return 'ownership'
        if 'copy' in check or 'value-param' in check or 'loop' in check:
            return 'copy'
        return 'container/string'
    return None


def subsystem(path):
    name = Path(path).name
    if 'Lua' in name or '/scripting/' in path:
        return 'Lua'
    if name.startswith(('StarNet', 'StarPacket', 'StarTcp', 'StarSocket', 'StarDataStream',
                        'StarClientReplication', 'StarWorldReplication', 'StarUniverseConnection')):
        return 'Network'
    if 'Render' in name or name.startswith(('StarDrawable', 'StarParticle')):
        return 'Rendering'
    return path.split('/')[1].capitalize()


def compare(report, total, summary, *, ci_inputs=None, publish=False):
    ci = ci_inputs is not None
    counts, locations = groups(report)
    known = {check: Counter(path.read_text().splitlines())
             for check, path in baseline_files().items() if not ci or check == MOVE_CHECK}
    unavailable = False
    status = 'Local snapshots'
    if ci:
        inventory, detail = lint_artifact.load(ci_inputs)
        unavailable = inventory is None
        status = f'Actions baseline: {detail}'
        if unavailable:
            status += '. Comparison unavailable for warnings and advice (—).'
        else:
            known.update((k, v) for k, v in inventory.items() if severity(k) != 'error')
        status += ' Blocking checks use the repository policy.'
    scope = 'Full' if report['full'] else 'Incremental'
    levels = {'error': 0, 'warning': 1, 'advice': 2}
    output = [f'## {scope} native diagnostics', '',
              f"{len(report['units'])}/{total} first-party C++ units; "
              f"{report['checkedTus']} units analyzed by clice.", '',
              status, '',
              '| Check | Level | Found | New | Resolved |', '|---|---|---:|---:|---:|']
    changes = []
    candidates = Counter()
    areas = defaultdict(Counter)
    blocked = False
    for check in sorted(known.keys() | counts.keys()):
        current = counts[check]
        baseline = known.get(check, Counter())
        level = severity(check)
        comparable = not unavailable or level == 'error'
        added = current - baseline if comparable else Counter()
        # Template instantiations can be absent on a partial scan. Never infer
        # removals or allow baseline refresh from that sample.
        resolved = (baseline - current).total() if report['full'] and comparable else None
        if level == 'error' and (added or resolved):
            blocked = True
        output.append(f"| `{check}` | {level} | {current.total()} | {added.total() if comparable else '—'} | "
                      f"{resolved if resolved is not None else '—'} |")
        for key, count in current.items():
            item = locations[check, key]
            path, message, _ = key.split('\t')
            if added[key]:
                changes.append((level, check, path, item['line'], added[key], message))
            area = category(check, item)
            if area and not path.startswith(('source/test/', 'source/benchmark/')):
                candidates[area, path] += count
                areas[subsystem(path)][area] += count
    if changes:
        output += ['', '### New diagnostics (first 30; full details in lint.json)', '']
        for level, check, path, line, count, message in sorted(
                changes, key=lambda row: (levels[row[0]], *row[1:4]))[:30]:
            text = f'{path}:{line} {check} (+{count}): {message[:220]}'
            output.append('- `' + text.replace('`', "'") + '`')
    if candidates:
        output += ['', '### Review candidates (static counts, not runtime costs)', '']
        columns = sorted({key[0] for key in candidates})
        output += ['| Subsystem | ' + ' | '.join(columns) + ' |',
                   '|---|' + '---:|' * len(columns)]
        for name, totals in sorted(areas.items()):
            output.append(f'| {name} | ' + ' | '.join(str(totals[c]) for c in columns) + ' |')
        output.append('')
        for area in sorted({key[0] for key in candidates}):
            files = Counter({p: n for (a, p), n in candidates.items() if a == area})
            top = ', '.join(f'`{p}` ({n})' for p, n in files.most_common(5))
            output.append(f'- {area}: {files.total()} — {top}')
    text = '\n'.join(output) + '\n'
    summary.write_text(text)
    print(text)
    if blocked:
        raise SystemExit('Review blocking diagnostic changes; see doc/development.md')
    if ci and publish and report['full']:
        lint_artifact.publish({k: v for k, v in counts.items() if severity(k) != 'error'}, ci_inputs)
