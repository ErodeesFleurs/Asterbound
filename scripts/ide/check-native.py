#!/usr/bin/env python3
"""Run the native diagnostic gate or refresh one reviewed rule from a full scan."""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from lint_artifact import compatible_inputs
from lint_report import compare, refresh, validate
from lint_scope import select_units

ROOT = Path(__file__).resolve().parents[2]
DATABASE = Path('build/clangd/compile_commands.json')
REPORT = Path('build/lint.json')
SUMMARY = Path('build/lint.md')


def inputs_digest(paths):
    digest = hashlib.sha256()
    for path in [DATABASE, Path('.clang-tidy'), Path('clice.toml'), *sorted(paths)]:
        digest.update(str(path).encode() + b'\0')
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def analyze(database, selected, workspace):
    # A shared editor cache may add provisional SDK or Windows files outside the CDB.
    shutil.copytree('source', workspace / 'source')
    for config in ('.clang-tidy', 'clice.toml'):
        shutil.copy(config, workspace)
    db = workspace / DATABASE
    db.parent.mkdir(parents=True)
    commands = []
    for entry in database:
        path = Path(entry['file'])
        if selected is not None and path not in selected:
            continue
        if path.suffix in ('.cpp', '.cppm'):
            entry['command'] += ' -Wpessimizing-move -Wredundant-move'
        commands.append(entry)
    # Keep source/../cmake/standard_headers pointing at the original checkout.
    src = str(ROOT / 'source') + '/'
    text = json.dumps(commands).replace(src + '../', str(ROOT) + '/')
    db.write_text(text.replace(src, str(workspace / 'source') + '/'))
    command = ['bash', 'scripts/ide/lint.sh', '-j', os.getenv('LINT_JOBS', '4'), '--json']
    result = subprocess.run(command, env={**os.environ, 'LINT_WORKSPACE': str(workspace)},
                            stdout=subprocess.PIPE, text=True)
    if result.returncode not in (0, 1):
        raise SystemExit(f'clice failed with exit code {result.returncode}')
    return json.loads(result.stdout.replace(str(workspace) + '/', str(ROOT) + '/'))


def main():
    os.chdir(ROOT)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ci', action='store_true', help='compare against the downloaded Actions inventory')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--base', help='PR base revision or :worktree; omit for a full scan')
    mode.add_argument('--update', metavar='CHECK', action='append', help='reviewed rule (repeatable)')
    args = parser.parse_args()
    if not DATABASE.is_file():
        raise SystemExit('Generate the IDE database with scripts/ide/configure-clangd.sh first')
    database = json.loads(DATABASE.read_text())
    units = {Path(entry['file']) for entry in database}
    required = {path for path in units if path.is_relative_to(ROOT / 'source')
                and path.suffix in ('.cpp', '.cppm')
                and not path.is_relative_to(ROOT / 'source/extern')
                and not path.is_relative_to(ROOT / 'source/application/discord')}
    for area in ('core', 'game', 'test', 'benchmark'):
        if not any(path.is_relative_to(ROOT / 'source' / area) for path in required):
            raise SystemExit(f'Incomplete IDE database: missing {area}')

    if args.update:
        report = json.loads(REPORT.read_text())
        if not report['full'] or report['inputs'] != inputs_digest(required):
            raise SystemExit('Baseline refresh requires a current full scan')
        validate(report, len(required))
        refresh(report, args.update)
        compare(report, len(required), SUMMARY)
        return

    REPORT.unlink(missing_ok=True)
    SUMMARY.unlink(missing_ok=True)
    selected = select_units(database, args.base) if args.base else None
    scope = required if selected is None else required & selected
    if selected == set():
        SUMMARY.write_text('No native inputs changed.\\n')
        print('No native inputs changed.')
        return
    if not scope:
        raise SystemExit('No active native units selected')
    full = selected is None
    print(f"Native diagnostics: {'full' if full else 'incremental'}, "
          f'{len(scope)}/{len(required)} first-party C++ units', flush=True)
    inputs = inputs_digest(scope)
    with TemporaryDirectory(dir=ROOT / 'build', prefix='native-lint.') as workspace:
        report = analyze(database, selected, Path(workspace))
    report.update(full=full, inputs=inputs, units=sorted(str(p.relative_to(ROOT)) for p in scope))
    REPORT.write_text(json.dumps(report, ensure_ascii=False) + '\n')
    validate(report, len(scope))
    if inputs != inputs_digest(scope):
        raise SystemExit('Inputs changed during analysis; rerun before comparing diagnostics')
    compare(report, len(required), SUMMARY,
            ci_inputs=compatible_inputs() if args.ci else None,
            publish=os.environ.get('GITHUB_EVENT_NAME') in ('schedule', 'workflow_dispatch'))


if __name__ == '__main__':
    main()
