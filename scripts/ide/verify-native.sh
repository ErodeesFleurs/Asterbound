#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname -- "${BASH_SOURCE[0]}")/../.."

usage() {
  echo 'Usage: scripts/ide/verify-native.sh [--full | --tests-only] [--test TARGET]... [--filter GTEST_FILTER]'
}

mode=worktree
tests=()
filter=${GTEST_FILTER:-}
while (($#)); do
  case $1 in
    --full|--tests-only)
      [[ $mode == worktree ]] || { usage >&2; exit 2; }
      mode=${1#--} ;;
    --test)
      [[ ${2:-} =~ ^[a-z0-9_]+_tests?$ ]] || { usage >&2; exit 2; }
      tests+=("$2")
      shift ;;
    --filter)
      [[ -n ${2:-} ]] || { usage >&2; exit 2; }
      filter=$2
      shift ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
  esac
  shift
done
if ((${#tests[@]} == 0)) && [[ $mode == tests-only || -n $filter ]]; then
  usage >&2
  exit 2
fi
for target in "${tests[@]}"; do
  case $target in
    game_tests|frontend_tests)
      : "${ASTERBOUND_ASSETS:?Set ASTERBOUND_ASSETS to your owned Starbound assets directory}"
      ASTERBOUND_ASSETS=$(realpath -e -- "$ASTERBOUND_ASSETS")
      export ASTERBOUND_ASSETS ;;
  esac
done

jobs=${LINT_JOBS:-${CMAKE_BUILD_PARALLEL_LEVEL:-4}}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo 'Expected a positive job count' >&2; exit 2; }
export LINT_JOBS=$jobs CMAKE_BUILD_PARALLEL_LEVEL=$jobs
mkdir -p build
exec 9>build/verify-native.lock
flock 9

if [[ $mode != tests-only ]]; then
  scope=()
  if [[ $mode == worktree ]]; then scope=(--base :worktree); fi
  nix develop -c bash scripts/ide/configure-clangd.sh
  nix develop .#lint -c env LINT_JOBS="$jobs" bash -ec '
    bash scripts/ide/check-native.sh "$@"
    python3 -B scripts/ide/check-borrows.py --gate --cache "$@"
  ' verify-native "${scope[@]}"
fi

if ((${#tests[@]})); then
  nix develop -c env CMAKE_BUILD_PARALLEL_LEVEL="$jobs" GTEST_FILTER="${filter:-*}" \
    GTEST_COLOR=no bash -eu -c '
    tree=$PWD/build/verify-native
    cmake -S source -B "$tree" -G Ninja -DBUILD_TESTING=ON \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
      -DCMAKE_BUILD_TYPE=Release -DSTAR_ENABLE_THINLTO=OFF \
      "-DCMAKE_C_FLAGS_RELEASE=-O2 -DNDEBUG" "-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG" \
      "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=$tree/dist" "-DSTAR_DYNAMIC_LIB_FIXTURE_DIR=$tree/dist"
    cmake --build "$tree" --target "$@"
    for target do
      launcher=()
      case $target in
        frontend_tests|renderer_regression_tests)
          launcher=(python3 scripts/ci/linux/with-test-display.py)
          if [[ $target == frontend_tests ]]; then launcher+=(--openbox); fi ;;
      esac
      "${launcher[@]}" ctest --test-dir "$tree" --no-tests=error --output-on-failure -R "^${target}$"
      # CTest counts executables, even when GoogleTest matched no cases.
      if ! grep -Eq "Running [1-9][0-9]* tests? from " "$tree/Testing/Temporary/LastTest.log"; then
        echo "$target: no GoogleTest cases selected by $GTEST_FILTER" >&2
        exit 1
      fi
    done
  ' verify-native "${tests[@]}"
fi
