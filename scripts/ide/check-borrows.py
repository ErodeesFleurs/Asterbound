#!/usr/bin/env python3
"""Offline Linux analysis: nix develop .#lint -c python3 -B scripts/ide/check-borrows.py"""

import argparse
import fcntl
import json
import os
import re
import shlex
import subprocess
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from contextlib import ExitStack
from graphlib import TopologicalSorter
from pathlib import Path
from tempfile import TemporaryDirectory

from analyzer_cache import AnalyzerCache, digest
from lint_scope import ROOT, _scan, select_units

CHECKS = ('-*,bugprone-unchecked-optional-access,bugprone-dangling-handle,'
          'bugprone-return-const-ref-from-parameter,bugprone-capturing-this-in-member-variable,'
          'cppcoreguidelines-avoid-capturing-lambda-coroutines')
ANALYZER_CHECKS = ('-*,clang-analyzer-core.*,clang-analyzer-cplusplus.Move,'
                   'clang-analyzer-cplusplus.PureVirtualCall,clang-analyzer-deadcode.DeadStores')
# Keep model-sensitive return/assignment diagnostics, moved-from contract
# tests and dead stores in the offline report, not the zero-baseline gate.
GATE_CHECKS = (
    'clang-analyzer-core.DivideZero', 'clang-analyzer-core.NullDereference',
    'clang-analyzer-core.StackAddressEscape', 'clang-analyzer-core.CallAndMessage',
    'clang-analyzer-core.uninitialized.Branch', 'clang-analyzer-core.uninitialized.ArraySubscript',
    'clang-analyzer-cplusplus.PureVirtualCall',
)
DIAGNOSTIC = re.compile(r'^(.+?):(\d+):(\d+): warning: (.+) \[([\w.-]+)\]$', re.MULTILINE)
NOTE = re.compile(r'^(.+?):(\d+):(\d+): note: (.+)$', re.MULTILINE)


def diagnostics(text, analyzer, *, notes=False):
    def location(file, line, column, message):
        path = Path(file)
        return {'file': str(path.relative_to(ROOT) if path.is_relative_to(ROOT) else path),
                    'line': int(line), 'column': int(column), 'message': message}

    matches = list(DIAGNOSTIC.finditer(text))
    for i, match in enumerate(matches):
        file, line, column, message, check = match.groups()
        if analyzer and not check.startswith('clang-analyzer-'):
            continue
        row = location(file, line, column, message)
        row['check'] = check
        if analyzer or notes:
            end = matches[i + 1].start() if i + 1 < len(matches) else len(text)
            row['notes'] = [location(*note.groups()) for note in NOTE.finditer(text, match.end(), end)]
        yield row


# The compiler, tidy and its C++ plugin must share the same LLVM and standard library ABI.
PIN = 'github:NixOS/nixpkgs/08188e72276848880a783b2a36619fe3766f3173'


def tool(package, binary):
    path = subprocess.check_output(['nix', 'build', '--no-link', '--print-out-paths',
                                    f'{PIN}#llvmPackages_23.{package}'], text=True).strip()
    return Path(path) / 'bin' / binary


def project_options(tidy):
    rules = json.loads((ROOT / 'scripts/ide/project-checks.json').read_text())
    names = [rule['Name'] for rule in rules]
    if (not names or len(set(names)) != len(names)
            or any(not re.fullmatch(r'asterbound-[a-z0-9-]+', name) for name in names)):
        raise SystemExit('Expected unique asterbound-* project checks')
    expected = {f'custom-{name}' for name in names}
    config = json.dumps({'Checks': '-*,' + ','.join(sorted(expected)), 'CustomChecks': rules})
    options = [tidy, '--experimental-custom-checks', '--config', config]
    # LLVM 23 --verify-config only knows built-in checks. Verify registration
    # separately; malformed matchers are diagnosed when the AST consumer runs.
    listing = subprocess.check_output([*options, '--list-checks'], text=True)
    enabled = {line.strip() for line in listing.splitlines() if line.startswith('    ')}
    if enabled != expected:
        raise SystemExit(f'Unexpected project checks: {sorted(enabled)}; expected {sorted(expected)}')
    return options, sorted(expected)


def flow_options(tidy, flow):
    rules = {'expected': 'asterbound-unchecked-expected',
             'reentrant': 'asterbound-reentrant-borrow',
             'async': 'asterbound-async-capture',
             'fast-math': 'asterbound-fast-math',
             'json-copy': 'asterbound-json-copy',
             'lua-stack': 'asterbound-lua-stack',
             'allocator': 'asterbound-allocator-family-escape',
             'wire': 'asterbound-wire-narrowing'}
    selected = list(rules) if flow == 'flows' else [flow]
    checks = [rules[key] for key in selected]
    plugins = ' '.join(f'"{key}"' for key in selected)
    expr = (f'let pkgs = (builtins.getFlake "{PIN}").legacyPackages.${{builtins.currentSystem}}; '
            f'in map (check: import ./scripts/ide/flow-check.nix {{ inherit pkgs check; }}) [ {plugins} ]')
    outputs = subprocess.check_output(['nix', 'build', '--no-link', '--print-out-paths',
                                       '--impure', '--expr', expr], text=True).splitlines()
    options = [tidy]
    for out in sorted(set(outputs)):
        options.extend(['--load', str(Path(out) / 'lib/flow-check.so')])
    options.extend(['--config', json.dumps({'Checks': '-*,' + ','.join(checks)})])
    registered = subprocess.check_output([*options, '--list-checks'], text=True).split()
    if missing := set(checks).difference(registered):
        raise SystemExit(f'Failed to register {sorted(missing)}')
    return options, checks


def analyze(work, analyzer, gate=False, base=None, cache=False, project=False, flow=None):
    db = json.loads(Path('build/clangd/compile_commands.json').read_text())
    scanned = {}
    selected = select_units(db, base, rules_by_output=scanned) if base else None
    if selected == set():
        print('No native inputs changed.')
        return None
    compiler = tool('clang-unwrapped', 'clang++')
    tidy = tool('clang-tools', 'clang-tidy-unwrapped')
    if flow:
        options, checks = flow_options(tidy, flow)
    elif project:
        options, checks = project_options(tidy)
    else:
        checks = ANALYZER_CHECKS if analyzer else CHECKS
        if gate:
            checks = '-*,' + ','.join(GATE_CHECKS)
        options = [tidy, '--config', json.dumps({'Checks': checks})]
        subprocess.run([*options, '--verify-config'], check=True)
    commands = [entry for entry in db if entry['file'].endswith(('.cpp', '.cppm'))
                and (selected is None or Path(entry['file']) in selected)]
    if gate or flow == 'flows':
        for area in ('core', 'game', 'test', 'benchmark'):
            if not any(Path(e['file']).is_relative_to(ROOT / 'source' / area) for e in db):
                raise SystemExit(f'Incomplete IDE database: missing {area}')
    libc = shlex.split((Path(os.environ['NIX_CC']) / 'nix-support/libc-cflags').read_text())
    store = AnalyzerCache(work, commands, [str(compiler), list(map(str, options)), libc, gate]) if cache else None
    entries = {entry['output']: entry for entry in commands}
    rules = ([rule for key, rule in scanned.items() if key in entries]
             if scanned else _scan(commands))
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
    imports = {}
    for rule in rules:
        key = rule['primary-output']
        imports[key] = {name: local.get((target(key), name), modules[name])
                        for name in (item['logical-name'] for item in rule.get('requires', ()))}
        graph.add(key, *imports[key].values())
    if len(entries) != len(commands) or {r['primary-output'] for r in rules} != entries.keys():
        raise ValueError('Incomplete dependency scan')
    for key, name in outputs.items():
        if cache:
            # Bind only the selected providers, never stale PCMs from a different target.
            outputs[key] = work / f'{digest(key)}.pcm'
        else:
            directory = work if key == modules[name] else work / target(key)
            directory.mkdir(exist_ok=True)
            outputs[key] = directory / f'{name}.pcm'
    source = ROOT / 'source'

    def run(key):
        if store:
            hit, result = store.lookup(key, entries[key], imports[key].values(), outputs.get(key))
            if hit:
                return result
        result = inspect_unit(key)
        if store:
            store.save(key, outputs.get(key), result)
        return result

    def inspect_unit(key):
        entry = entries[key]
        path = Path(entry['file'])
        args = shlex.split(entry['command'])
        end = next(i for i, arg in enumerate(args) if arg.endswith('.modmap') or arg == '-o')
        flags = [*args[1:end], *libc]
        if store:
            # clang-tidy needs the complete module map, including imports hidden
            # behind a non-exported import. Keep the consumer's local providers.
            providers = imports[key].copy()
            pending = list(providers.values())
            while pending:
                for name, dep in imports[pending.pop()].items():
                    if name not in providers:
                        providers[name] = dep
                        pending.append(dep)
            flags.extend(f'-fmodule-file={name}={outputs[dep]}' for name, dep in providers.items())
        else:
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
        cmd = [*options, path, '--', *flags]
        if gate:
            # Enforce severity independently of the diagnostic text parser.
            cmd.insert(1, '--warnings-as-errors=' + ','.join(GATE_CHECKS))
        result = subprocess.run(cmd, check=False, cwd=entry['directory'], capture_output=True, text=True)
        # LLVM 23's optional dataflow visitor can crash on imported pair fields.
        # Materialize their declarations locally, without removing any checks.
        pair = (result.returncode == -11 and 'UncheckedOptionalAccess' in result.stderr
                and re.search(r'transferCFGBlock: Element .*\nStmt:\nMemberExpr .*?(?:->|\.)(?:first|second) ',
                              result.stderr))
        if pair:
            result = subprocess.run([*cmd, '-include', 'utility'], check=False, cwd=entry['directory'],
                                    capture_output=True, text=True)
        if result.returncode or ((project or flow) and '[clang-tidy-config]' in result.stdout + result.stderr):
            raise RuntimeError(f'{path}: {result.stdout[:6000]} {result.stderr[:1500]}')
        rows = [row for row in diagnostics(result.stdout, analyzer, notes=flow in ('flows', 'reentrant', 'async', 'lua-stack', 'allocator'))
                if not (project or flow) or row['check'] in checks]
        return str(path.relative_to(ROOT)), bool(pair), rows

    graph.prepare()
    units, preambles, findings = set(), set(), {}
    with ThreadPoolExecutor(int(os.getenv('LINT_JOBS', '4'))) as pool:
        pending = {}
        while graph.is_active():
            for key in graph.get_ready():
                pending[pool.submit(run, key)] = key
            for job in wait(pending, return_when=FIRST_COMPLETED).done:
                result = job.result()
                key = pending.pop(job)
                graph.done(key)
                if result:
                    path, pair, rows = result
                    units.add(path)
                    if pair:
                        preambles.add(path)
                    for i, row in enumerate(rows):
                        if analyzer or (flow and flow != 'expected'):
                            # Preserve distinct paths ending at the same source location.
                            row.update(unit=path, target=target(key))
                            identity = (path, key, i)
                        else:
                            identity = tuple(row.values())
                        findings[identity] = row
    if store:
        store.finish()
    if not units:
        raise SystemExit('No active native units analyzed')
    report = {'units': sorted(units), 'utilityPreamble': sorted(preambles),
                  'findings': [findings[k] for k in sorted(findings)]}
    if analyzer or project or flow:
        report['checks'] = checks
    return report


if __name__ == '__main__':
    os.chdir(ROOT)
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--analyzer', action='store_true',
                      help='run Clang Static Analyzer and retain diagnostic paths in build/analyzer.json')
    mode.add_argument('--gate', action='store_true', help='fail on high-confidence analyzer findings')
    mode.add_argument('--project', action='store_true', help='report project AST checks in build/project-checks.json')
    mode.add_argument('--expected', dest='flow', action='store_const', const='expected',
                      help='review std::expected accesses in build/expected.json')
    mode.add_argument('--reentrant', dest='flow', action='store_const', const='reentrant',
                      help='review borrows across callbacks in build/reentrant.json')
    mode.add_argument('--async-capture', dest='flow', action='store_const', const='async',
                      help='review escaping lambda captures in build/async.json')
    mode.add_argument('--fast-math', dest='flow', action='store_const', const='fast-math',
                      help='review floating-point classification assumptions in build/fast-math.json')
    mode.add_argument('--json-copy', dest='flow', action='store_const', const='json-copy',
                      help='review read-only JSON copies in build/json-copy.json')
    mode.add_argument('--lua-stack', dest='flow', action='store_const', const='lua-stack',
                      help='review Lua stack paths and string borrows in build/lua-stack.json')
    mode.add_argument('--allocator', dest='flow', action='store_const', const='allocator',
                      help='review allocator family handoffs in build/allocator.json')
    mode.add_argument('--wire', dest='flow', action='store_const', const='wire',
                      help='review DataStream narrowing in build/wire.json')
    mode.add_argument('--flows', dest='flow', action='store_const', const='flows',
                      help='run all Asterbound flow checks together in build/flows.json')
    parser.add_argument('--base', help='PR base revision or :worktree for gate, project or flow checks')
    parser.add_argument('--cache', action='store_true', help='reuse validated local module and analysis outputs')
    args = parser.parse_args()
    if args.base and not (args.gate or args.project or args.flow):
        parser.error('--base requires --gate, --project or a flow check')
    name = args.flow or ('project-checks' if args.project else 'analyzer-gate' if args.gate
                         else 'analyzer' if args.analyzer else 'borrows')
    report = Path('build') / f'{name}.json'
    with ExitStack() as stack:
        lock = stack.enter_context(report.with_suffix('.lock').open('a'))
        fcntl.flock(lock, fcntl.LOCK_EX)
        report.unlink(missing_ok=True)
        if args.cache:
            work = ROOT / 'build' / 'analysis-cache' / name
            work.mkdir(parents=True, exist_ok=True)
        else:
            work = Path(stack.enter_context(TemporaryDirectory(dir=ROOT / 'build', prefix=f'{name}.')))
        data = analyze(work, args.analyzer or args.gate, args.gate, args.base, args.cache, args.project, args.flow)
        if data is None:
            raise SystemExit(0)
        report.write_text(json.dumps(data, indent=2) + '\n')
        print(f"{len(data['units'])} files; {len(data['findings'])} findings in {report}")
