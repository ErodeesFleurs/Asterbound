"""Select C++ translation units for a commit range or the local worktree."""

import json
import os
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]


def _changed_units(base):
    # Expose renames as delete/add. Even a deleted file recreated locally is a deletion.
    worktree = base == ':worktree'
    revisions = ['--no-renames', '--end-of-options', *([] if worktree else [base]), 'HEAD', '--']
    if subprocess.run(['git', 'diff', '--quiet', '--diff-filter=am', *revisions], cwd=ROOT).returncode:
        return None
    names = subprocess.check_output(['git', 'diff', '--name-only', '-z', *revisions], cwd=ROOT)
    if worktree:
        names += subprocess.check_output(['git', 'ls-files', '--others', '--exclude-standard', '-z'], cwd=ROOT)
    changed = set()
    for name in names.split(b'\0'):
        if not name:
            continue
        path = Path(os.fsdecode(name))
        if path == Path('README.md'):
            continue
        if path.parts[0] in ('doc', 'assets') and path.suffix in ('.md', '.lua', '.png', '.patch', '.config'):
            continue
        if (path.suffix not in ('.cpp', '.cppm') or not path.is_relative_to('source')
                or path.is_relative_to('source/extern') or path.is_relative_to('source/application/discord')):
            return None
        changed.add(ROOT / path)
    return changed


def _scan(commands):
    # The bulk scanner bypasses Nix's compiler wrapper. The IDE database already
    # carries dependency and libc++ flags, but not Clang's resource dir or glibc.
    flags = ''
    if compiler := os.environ.get('NIX_CC'):
        support = Path(compiler) / 'nix-support'
        flags = ' '.join((support / name).read_text().strip() for name in ('cc-cflags', 'libc-cflags'))

    # CMake's response files are outputs of dependency discovery, not inputs.
    # Do not require a build or consume possibly stale module maps.
    def scan_entry(entry):
        command = re.sub(r' @\S+\.modmap(?= )', '', entry['command'])
        if '.modmap' in command:
            raise ValueError(f"Unrecognized module map argument for {entry['file']}")
        return {**entry, 'command': f'{command} {flags}'}

    with TemporaryDirectory() as directory:
        db = Path(directory) / 'compile_commands.json'
        with db.open('w') as out:
            json.dump([scan_entry(entry) for entry in commands], out)
        data = subprocess.check_output(['clang-scan-deps', '-format=p1689', '-j',
                                        os.environ.get('LINT_JOBS', '4'), f'-compilation-database={db}'])
    return json.loads(data)['rules']


def _expand(selected, edges):
    pending = list(selected)
    while pending:
        for path in edges.get(pending.pop(), ()):
            if path not in selected:
                selected.add(path)
                pending.append(path)


def select_units(database: list[dict], base: str | None, *, rules_by_output=None) -> set[Path] | None:
    """Return absolute CDB paths, an empty set for unrelated changes, or None for a full run.

    Optionally return the complete validated P1689 scan for reuse with the same CDB.
    """
    if rules_by_output is not None:
        rules_by_output.clear()
    if not base:
        return None
    try:
        selected = _changed_units(base)
        if not selected:
            return selected
        commands = [entry for entry in database if not entry['file'].endswith('.c')]
        outputs = {entry['output']: Path(entry['file']) for entry in commands}
        if len(outputs) != len(commands) or not selected.issubset(outputs.values()):
            return None

        # Several targets compile the same source. Union their imports, including
        # the implicit primary interface reported for module implementation units.
        providers = {}
        importers = defaultdict(set)
        rules = _scan(commands)
        for rule in rules:
            path = outputs.pop(rule['primary-output'])
            if path.suffix == '.cppm' and not rule.get('provides'):
                return None
            for module in rule.get('provides', ()):
                if providers.setdefault(module['logical-name'], path) != path:
                    return None
            for module in rule.get('requires', ()):
                importers[module['logical-name']].add(path)
        if outputs:
            return None

        consumers = defaultdict(set)
        dependencies = defaultdict(set)
        for name, paths in importers.items():
            provider = providers[name]
            consumers[provider].update(paths)
            for path in paths:
                dependencies[path].add(provider)
        # Do not fan back out from prerequisites such as std to their other users.
        _expand(selected, consumers)
        _expand(selected, dependencies)
        if rules_by_output is not None:
            rules_by_output.update((rule['primary-output'], rule) for rule in rules)
        return selected
    except (OSError, subprocess.CalledProcessError, KeyError, ValueError) as error:
        print(f'Cannot determine incremental lint scope; running full analysis: {error}', file=sys.stderr)
        return None
