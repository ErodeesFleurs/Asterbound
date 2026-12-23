#!/usr/bin/env bash
set -euo pipefail

tar -cf - "$2" | zstd -T0 -10 -o "$1"
