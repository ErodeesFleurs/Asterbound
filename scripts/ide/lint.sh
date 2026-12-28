#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname -- "${BASH_SOURCE[0]}")/../.."

tidy=${CLANG_TIDY:-clang-tidy}
if ! "$tidy" --version | grep -Eq 'LLVM version 23\.1\.7([[:space:]]|$)'; then
  echo 'Set CLANG_TIDY to clang-tidy 23.1.7.' >&2
  exit 2
fi
if [[ $(clice --version) != 'clice version 1.0.0+g125e55d' ]]; then
  echo 'Use clice 1.0.0+g125e55d for the native diagnostics baseline.' >&2
  exit 2
fi
"$tidy" --verify-config >&2
if [[ ! -s build/clangd/compile_commands.json ]]; then
  echo 'Run nix develop -c bash scripts/ide/configure-clangd.sh first.' >&2
  exit 2
fi
exec clice lint --workspace "${LINT_WORKSPACE:-$PWD}" "$@"
