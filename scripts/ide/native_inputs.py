"""Source coverage and content identity shared by native analysis and triage."""

import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATABASE = Path('build/clangd/compile_commands.json')


def inputs_digest(paths):
    digest = hashlib.sha256()
    for path in [DATABASE, Path('.clang-tidy'), Path('clice.toml'), *sorted(paths)]:
        digest.update(str(path).encode() + b'\0')
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def database_inputs():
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
    return database, required
