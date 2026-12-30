#!/usr/bin/env python3
"""Offline Linux analysis: nix develop .#lint -c python3 -B scripts/ide/check-borrows.py"""

import json
import os
import re
import shlex
import subprocess
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from graphlib import TopologicalSorter
from pathlib import Path
from tempfile import TemporaryDirectory

from lint_scope import ROOT, _scan

CHECKS = ('-*,bugprone-unchecked-optional-access,bugprone-dangling-handle,'
          'bugprone-return-const-ref-from-parameter,bugprone-capturing-this-in-member-variable,'
          'cppcoreguidelines-avoid-capturing-lambda-coroutines')
DIAGNOSTIC = re.compile(r'^(.+?):(\d+):(\d+): warning: (.+) \[([\w-]+)\]$', re.M)


def tool(package, binary):
    # Match check-native.sh. Equal version numbers alone don't make xclang PCMs readable.
    pin = 'github:NixOS/nixpkgs/08188e72276848880a783b2a36619fe3766f3173'
    path = subprocess.check_output(['nix', 'build', '--no-link', '--print-out-paths',
                                    f'{pin}#llvmPackages_23.{package}'], text=True).strip()
    return Path(path) / 'bin' / binary


def analyze(work):
    compiler = tool('clang-unwrapped', 'clang++')
    tidy = tool('clang-tools', 'clang-tidy-unwrapped')
    config = json.dumps({'Checks': CHECKS})
    subprocess.run([tidy, '--verify-config', '--config', config], check=True)
    db = json.loads(Path('build/clangd/compile_commands.json').read_text())
    commands = [entry for entry in db if entry['file'].endswith(('.cpp', '.cppm'))]
    entries = {entry['output']: entry for entry in commands}
    rules = _scan(commands)
    # Test binaries build their own interfaces, sometimes with different SDK
    # defines. Prefer the target-local variant; never publish it to other targets.
    def target(key):
        return key.split('/CMakeFiles/')[1].split('/')[0]

    modules, local, outputs = {}, {}, {}
    for rule in rules:
        key = rule['primary-output']
        for provided in rule.get('provides', ()):
            name = provided['logical-name']
            provider = modules.setdefault(name, key)
            if entries[provider]['file'] != entries[key]['file']:
                raise ValueError(f'Conflicting providers for {name}')
            if '/test/CMakeFiles/' not in key:
                modules[name] = key
            local[target(key), name] = key
            outputs[key] = name
    graph = TopologicalSorter()
    for rule in rules:
        key = rule['primary-output']
        graph.add(key, *(local.get((target(key), name), modules[name])
                         for name in (item['logical-name'] for item in rule.get('requires', ()))))
    if len(entries) != len(commands) or {r['primary-output'] for r in rules} != entries.keys():
        raise ValueError('Incomplete dependency scan')
    for key, name in outputs.items():
        directory = work if key == modules[name] else work / target(key)
        directory.mkdir(exist_ok=True)
        outputs[key] = directory / f'{name}.pcm'
    libc = shlex.split((Path(os.environ['NIX_CC']) / 'nix-support/libc-cflags').read_text())
    source = ROOT / 'source'

    def run(key):
        entry = entries[key]
        path = Path(entry['file'])
        args = shlex.split(entry['command'])
        end = next(i for i, arg in enumerate(args) if arg.endswith('.modmap') or arg == '-o')
        flags = [*args[1:end], *libc]
        if (work / target(key)).is_dir():
            flags.append(f'-fprebuilt-module-path={work / target(key)}')
        flags.append(f'-fprebuilt-module-path={work}')
        if pcm := outputs.get(key):
            # Emitting the object also instantiates default constructors needed by
            # importers of nested expected<T, E> members (unlike --precompile).
            obj = pcm.with_suffix('.o')
            subprocess.run([compiler, *flags, '-c', path, f'-fmodule-output={pcm}', '-o', obj],
                           cwd=entry['directory'], check=True)
            obj.unlink()
        if (not path.is_relative_to(source) or path.is_relative_to(source / 'extern')
                or path.is_relative_to(source / 'application/discord')):
            return None
        cmd = [tidy, '--config', config, path, '--', *flags]
        result = subprocess.run(cmd, cwd=entry['directory'], capture_output=True, text=True)
        # LLVM 23's optional dataflow visitor can crash on imported pair fields.
        # Materialize their declarations locally, without removing any checks.
        pair = (result.returncode == -11 and 'UncheckedOptionalAccess' in result.stderr
                and re.search(r'transferCFGBlock: Element .*\nStmt:\nMemberExpr .*?(?:->|\.)(?:first|second) ',
                              result.stderr))
        if pair:
            result = subprocess.run([*cmd, '-include', 'utility'], cwd=entry['directory'],
                                    capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(f'{path}: {result.stdout[:1500]} {result.stderr[:1500]}')
        findings = [dict(file=str(Path(f).relative_to(ROOT)), line=int(line), column=int(col),
                         message=msg, check=check)
                    for f, line, col, msg, check in DIAGNOSTIC.findall(result.stdout)]
        return str(path.relative_to(ROOT)), bool(pair), findings

    graph.prepare()
    units, preambles, findings = set(), set(), {}
    with ThreadPoolExecutor(int(os.getenv('LINT_JOBS', '4'))) as pool:
        pending = {}
        while graph.is_active():
            for key in graph.get_ready():
                pending[pool.submit(run, key)] = key
            for job in wait(pending, return_when=FIRST_COMPLETED).done:
                result = job.result()
                graph.done(pending.pop(job))
                if result:
                    path, pair, rows = result
                    units.add(path)
                    if pair:
                        preambles.add(path)
                    for row in rows:
                        findings[tuple(row.values())] = row
    return dict(units=sorted(units), utilityPreamble=sorted(preambles),
                findings=[findings[k] for k in sorted(findings)])


if __name__ == '__main__':
    os.chdir(ROOT)
    report = Path('build/borrows.json')
    report.unlink(missing_ok=True)
    with TemporaryDirectory(dir=ROOT / 'build', prefix='borrows.') as tmp:
        data = analyze(Path(tmp))
    report.write_text(json.dumps(data, indent=2) + '\n')
    print(f"{len(data['units'])} files; {len(data['findings'])} findings in {report}")
