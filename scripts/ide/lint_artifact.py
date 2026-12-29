"""Exchange non-blocking diagnostic inventories between trusted runs and PRs."""

import hashlib
import json
import os
import re
import subprocess
from collections import Counter
from pathlib import Path

SOURCE = Path('build/lint-source.json')
DOWNLOAD = Path('build/lint-download/baseline.json')
EXPORT = Path('build/lint-export/baseline.json')


def compatible_inputs():
    files = ('.clang-tidy', 'clice.toml', 'flake.lock', 'flake.nix',
             'scripts/ide/configure-clangd.sh', 'scripts/ide/check-native.py',
             'scripts/ide/lint_report.py', 'scripts/ide/lint.sh')
    digest = hashlib.sha256()
    for path in files:
        digest.update(hashlib.sha256(Path(path).read_bytes()).digest())
    return {'schema': 1, 'config': digest.hexdigest(),
            'versions': [subprocess.check_output([tool, '--version'], text=True).strip()
                         for tool in ('clang++', 'clice', os.environ['CLANG_TIDY'])]}


def origin(run, sha):
    return {'repository': os.environ['GITHUB_REPOSITORY'], 'run': str(run), 'sha': sha}


def publish(counts, inputs):
    payload = {'origin': origin(os.environ['GITHUB_RUN_ID'], os.environ['GITHUB_SHA']),
               'inputs': inputs, 'checks': counts}
    EXPORT.parent.mkdir(parents=True, exist_ok=True)
    EXPORT.write_text(json.dumps(payload, sort_keys=True) + '\n')


def load(inputs):
    try:
        source = json.loads(SOURCE.read_text())
        payload = json.loads(DOWNLOAD.read_text())
        if payload['origin'] != source:
            return None, 'source mismatch'
        if payload['inputs'] != inputs:
            return None, 'toolchain or configuration changed'
        checks = payload['checks']
        if not isinstance(checks, dict):
            return None, 'invalid inventory'
        for name, entries in checks.items():
            if (not re.fullmatch('[a-zA-Z0-9_.-]+', name) or not isinstance(entries, dict)
                    or any(type(n) is not int or n < 1 or key.count('\t') != 2
                           for key, n in entries.items())):
                return None, 'invalid inventory'
        return {k: Counter(v) for k, v in checks.items()}, f"run {source['run']} at {source['sha'][:12]}"
    except FileNotFoundError:
        return None, 'no matching artifact downloaded'
    except (ValueError, KeyError, TypeError):
        return None, 'invalid artifact metadata'


def trusted_run(run, repo, branch):
    return (run['event'] in ('schedule', 'workflow_dispatch')
            and run['head_branch'] == branch and run['conclusion'] == 'success'
            and (run.get('head_repository') or {}).get('full_name') == repo)


def fetch():
    repo = os.environ['GITHUB_REPOSITORY']
    branch = os.environ['DEFAULT_BRANCH']
    base = os.environ.get('PR_BASE') or 'HEAD'
    api = f'repos/{repo}/actions/workflows/native-diagnostics.yml/runs'
    SOURCE.unlink(missing_ok=True)
    DOWNLOAD.unlink(missing_ok=True)
    try:
        data = subprocess.check_output(['gh', 'api', '--method', 'GET', api, '-f', 'status=success',
                                        '-f', f'branch={branch}', '-f', 'per_page=100'])
        for run in json.loads(data)['workflow_runs']:
            if not trusted_run(run, repo, branch):
                continue
            sha = run['head_sha']
            if subprocess.run(['git', 'merge-base', '--is-ancestor', sha, base]).returncode:
                continue
            result = subprocess.run(['gh', 'run', 'download', str(run['id']), '--repo', repo,
                                     '--name', f"native-baseline-{run['run_attempt']}",
                                     '--dir', str(DOWNLOAD.parent)])
            if not result.returncode and DOWNLOAD.is_file():
                SOURCE.write_text(json.dumps(origin(run['id'], sha)))
            return
    except (subprocess.CalledProcessError, OSError, ValueError, KeyError, TypeError) as error:
        print(f'Cannot fetch native baseline: {error}')


if __name__ == '__main__':
    fetch()
