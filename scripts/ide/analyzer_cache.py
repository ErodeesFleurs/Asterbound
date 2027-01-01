"""Local cache for the pinned Linux analyzer. CI uses a clean workspace."""

import hashlib
import json
import os
from pathlib import Path

from lint_scope import ROOT


def digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


def stamp(path):
    # Clang validates timestamps on PCM load. Content also catches restored mtimes.
    with path.open('rb') as stream:
        return [os.fstat(stream.fileno()).st_mtime_ns, hashlib.file_digest(stream, 'sha256').hexdigest()]


def shared_inputs():
    # P1689 describes named modules, not textual includes. Treat the small local
    # header set conservatively; external dependencies have immutable Nix paths.
    paths = [Path(__file__), ROOT / 'scripts/ide/check-borrows.py', ROOT / 'scripts/ide/lint_scope.py',
             ROOT / '.clang-tidy', ROOT / 'build/clangd/compile_commands.json']
    for directory in (ROOT / 'source', ROOT / 'cmake/standard_headers', ROOT / 'build/clangd'):
        for path in directory.rglob('*'):
            if path.suffix in ('.cpp', '.cppm') or not path.is_file():
                continue
            if directory.name == 'clangd' and path.suffix not in ('.h', '.hpp', '.inc', '.inl'):
                continue
            paths.append(path)
    return {str(path): stamp(path) for path in paths}


class AnalyzerCache:
    def __init__(self, work, commands, settings):
        self.work = work
        self.shared = shared_inputs()
        # The database is regenerated on configure. Only each unit's actual
        # command affects its key; check the whole database for concurrent edits.
        inputs = {k: v for k, v in self.shared.items() if not k.endswith('/compile_commands.json')}
        env = {k: os.getenv(k) for k in ('CPATH', 'CPLUS_INCLUDE_PATH', 'C_INCLUDE_PATH',
                                         'SDKROOT', 'COMPILER_PATH', 'SOURCE_DATE_EPOCH')}
        self.policy = digest([settings, inputs, env])
        self.sources = {p: stamp(p) for p in {Path(c['file']) for c in commands}}
        self.versions = {}
        self.hits = set()

    def lookup(self, key, entry, dependencies, pcm):
        version = digest([self.policy, entry, self.sources[Path(entry['file'])],
                          [(dep, self.versions[dep]) for dep in dependencies]])
        self.versions[key] = version
        record = self.work / (digest(key) + '.json')
        try:
            data = json.loads(record.read_bytes())
            if (data['version'] == version and data['pcm'] == (stamp(pcm) if pcm else None)
                    and data['checksum'] == digest(data['result'])):
                self.hits.add(key)
                self.versions[key] = digest([version, data['pcm']])
                return True, data['result']
        except (FileNotFoundError, ValueError, KeyError, TypeError):
            pass
        record.unlink(missing_ok=True)
        return False, None

    def save(self, key, pcm, result):
        version = self.versions[key]
        output = stamp(pcm) if pcm else None
        self.versions[key] = digest([version, output])
        record = self.work / (digest(key) + '.json')
        temporary = record.with_suffix('.tmp')
        temporary.write_text(json.dumps({'version': version, 'pcm': output, 'result': result,
                                         'checksum': digest(result)}))
        temporary.replace(record)

    def finish(self):
        if self.shared != shared_inputs() or any(stamp(p) != old for p, old in self.sources.items()):
            for key in self.versions.keys() - self.hits:
                (self.work / (digest(key) + '.json')).unlink(missing_ok=True)
            raise SystemExit('Inputs changed during analysis; rerun before using results')
        print(f'Analyzer cache: {len(self.hits)} hits, {len(self.versions) - len(self.hits)} misses')
