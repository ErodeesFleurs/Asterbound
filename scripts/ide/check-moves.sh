#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname -- "${BASH_SOURCE[0]}")/../.."
mkdir -p build
# The compiler flake pins LLVM tools 23.1.0, not the 23.1.7 diagnostic baseline.
if [[ -z ${CLANG_TIDY:-} ]]; then
  tools=$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/08188e72276848880a783b2a36619fe3766f3173#llvmPackages_23.clang-tools)
  export CLANG_TIDY="$tools/bin/clang-tidy"
fi
# Editor sessions can register provisional Windows/SDK units outside the CDB.
# Give the gate its own workspace so only the configured build is checked.
export LINT_WORKSPACE
LINT_WORKSPACE=$(mktemp -d "$PWD/build/moves.XXXXXXXX")
trap 'rm -rf "$LINT_WORKSPACE"' EXIT
cp -R source .clang-tidy clice.toml "$LINT_WORKSPACE/"
mkdir -p "$LINT_WORKSPACE/build/clangd"
python3 - "$LINT_WORKSPACE" <<'PY'
from pathlib import Path
import sys
db = Path('build/clangd/compile_commands.json')
root = str(Path.cwd()) + '/'
commands = db.read_text().replace(root + 'source/../', root)
(Path(sys.argv[1]) / db).write_text(commands.replace(root + 'source/', sys.argv[1] + '/source/'))
PY
status=0
bash scripts/ide/lint.sh -j "${LINT_JOBS:-4}" --json > "$LINT_WORKSPACE/report.json" || status=$?
# clice also exits 1 for unrelated findings. Validate completion in the report.
if ((status > 1)); then exit "$status"; fi
python3 - "$LINT_WORKSPACE" <<'PY'
from pathlib import Path
import sys
report = (Path(sys.argv[1]) / 'report.json').read_text()
Path('build/lint.json').write_text(report.replace(sys.argv[1] + '/', str(Path.cwd()) + '/'))
PY
python3 scripts/ide/check-moves.py
