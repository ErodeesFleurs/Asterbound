#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname -- "${BASH_SOURCE[0]}")/../.."
# Match the clang-tidy version checked by lint.sh, independently of the compiler.
if [[ -z ${CLANG_TIDY:-} ]]; then
  tools=$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/08188e72276848880a783b2a36619fe3766f3173#llvmPackages_23.clang-tools)
  export CLANG_TIDY="$tools/bin/clang-tidy"
fi
exec python3 -B scripts/ide/check-native.py "$@"
