#!/usr/bin/env python3
"""Exercise the local cache with real Clang modules in the lint shell."""

import json
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from time import monotonic


ROOT = Path(__file__).resolve().parents[2]


def exercise(root):
    ide = root / 'scripts/ide'
    ide.mkdir(parents=True)
    for name in ('check-borrows.py', 'analyzer_cache.py', 'lint_scope.py', 'project-checks.json',
                 'ExpectedAccess.cpp', 'expected-check.nix'):
        shutil.copy(ROOT / 'scripts/ide' / name, ide)
    shutil.copy(ROOT / '.clang-tidy', root)
    build = root / 'build/clangd'
    build.mkdir(parents=True)
    db = build / 'compile_commands.json'
    entries = []

    def unit(name, text):
        path = root / 'source' / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        output = f'{path.parent.name}/CMakeFiles/example.dir/{path.name}.o'
        command = shlex.join([shutil.which('clang++'), '-std=c++23', '-o', output, '-c', str(path)])
        entries.append(dict(command=command, file=str(path), directory=str(build), output=output))
        return path

    base = unit('core/base.cppm', 'export module base;\nexport constexpr int N = 2;\n')
    unit('game/wrapper.cppm', 'export module wrapper;\nimport base;\nexport constexpr int D = N;\n')
    unit('test/use.cpp', 'import wrapper;\nint divide(int x) { return x / D; }\n')
    leaf = unit('benchmark/other.cpp', 'int other() { return 1; }\n')
    db.write_text(json.dumps(entries))

    def run(label, hits=None, failure=False):
        args = [sys.executable, '-B', str(ide / 'check-borrows.py'), '--gate']
        if hits is not None:
            args.append('--cache')
        start = monotonic()
        result = subprocess.run(args, cwd=root, text=True, capture_output=True)
        print(f'{label}: {monotonic() - start:.2f}s', flush=True)
        report = root / 'build/analyzer-gate.json'
        if failure:
            if not result.returncode or report.exists() or 'clang-analyzer-core.DivideZero' not in result.stderr:
                raise RuntimeError(result.stdout + result.stderr)
            return
        if result.returncode or (hits is not None and f'{hits} hits, {4 - hits} misses' not in result.stdout):
            raise RuntimeError(result.stdout + result.stderr)
        return json.loads(report.read_text())

    clean = run('uncached')
    if len(clean['units']) != 4 or clean['findings']:
        raise RuntimeError(clean)
    for label, hits in [('cold', 0), ('warm', 4)]:
        if run(label, hits) != clean:
            raise RuntimeError('Cached and uncached inventories differ')
    leaf.write_text('int other() { return 2; }\n')
    run('leaf', 3)
    entries[-1]['command'] = entries[-1]['command'].replace(' -o ', ' -DLOCAL=1 -o ')
    db.write_text(json.dumps(entries))
    run('flags', 3)
    for pcm in (root / 'build/analysis-cache/analyzer-gate').glob('*.pcm'):
        pcm.write_bytes(b'corrupt')
    run('damaged PCMs', 1)
    (root / 'source/core/options.h').write_text('#define SCALE 3\n')
    run('header change', 0)
    old = base.stat()
    base.write_text(base.read_text().replace('N = 2', 'N = 0'))
    os.utime(base, ns=(old.st_atime_ns, old.st_mtime_ns))
    run('transitive failure', 0, failure=True)
    run('failed results not reused', 0, failure=True)
    base.write_text(base.read_text().replace('N = 0', 'N = 3'))
    run('repair', 1)

    # Imported declarations, both operand orders, and a lookalike method.
    base.write_text('export module base;\nexport constexpr int N = 3;\n'
                    'export namespace Star { struct String { unsigned utf8_size() const; }; }\n')
    leaf.write_text('import base;\nstruct Other { unsigned utf8_size() const; };\n'
                    'bool a(Star::String s) { return s.utf8_size() == 0; }\n'
                    'bool b(Star::String s) { return 0 == s.utf8_size(); }\n'
                    'bool c(Other s) { return s.utf8_size() == 0; }\n'
                    'bool d(Star::String s) { return s.utf8_size() == 1; }\n')
    args = [sys.executable, '-B', str(ide / 'check-borrows.py'), '--project', '--cache']
    report = root / 'build/project-checks.json'
    for _ in range(2):
        subprocess.run(args, cwd=root, check=True)
        rows = json.loads(report.read_text())['findings']
        if [(r['check'], r['line']) for r in rows] != [('custom-asterbound-string-empty', 3),
                                                       ('custom-asterbound-string-empty', 4)]:
            raise RuntimeError(rows)
    registry = ide / 'project-checks.json'
    rules = json.loads(registry.read_text())
    rules[0]['Query'] = 'match unknownMatcher()'
    registry.write_text(json.dumps(rules))
    bad = subprocess.run(args, cwd=root, capture_output=True, text=True)
    if not bad.returncode or report.exists() or 'unknownMatcher' not in bad.stderr:
        raise RuntimeError('Invalid query did not invalidate the cache and fail analysis')

    # Exercise the actual libc++ specialization, including a loop back-edge.
    headers = (Path(os.environ['NIX_CC']) / 'nix-support/libcxx-cxxflags').read_text().strip()
    entries[-1]['command'] = entries[-1]['command'].replace(' -o ', f' {headers} -o ')
    db.write_text(json.dumps(entries))
    leaf.write_text('''#include <expected>
struct Item { int x; };
using R = std::expected<Item, int>;
R get();
void change(R&);
int bad(R r) { return r->x; }
int deref(R r) { return (*r).x; }
int wrong(R r) { if (r) return r.error(); return 0; }
int raw() { return get().value().x; }
int ok(R r) { if (!r) return r.error(); return r->x; }
int branch(R r) { return r.has_value() ? (*r).x : r.error(); }
bool both(R r) { return r && r.value().x; }
int changed(R r) { if (!r) return 0; change(r); return r->x; }
int loop(R r, bool b) { if (!r) return 0; while (b) { int i = r->x; r = get(); } return 0; }
int init() { R r = Item{}; return r->x; }
int failed() { R r = std::unexpected(1); return r.error(); }
int moved(R r) { if (r) return 0; return std::move(r.error()); }
''')
    for _ in range(2):
        subprocess.run([*args[:-2], '--expected', '--cache'], cwd=root, check=True)
        rows = json.loads((root / 'build/expected.json').read_text())['findings']
        if sorted(r['line'] for r in rows) != [6, 7, 8, 9, 13, 14]:
            raise RuntimeError(rows)


if __name__ == '__main__':
    with TemporaryDirectory() as temporary:
        exercise(Path(temporary))
