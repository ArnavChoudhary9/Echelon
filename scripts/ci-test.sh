#!/usr/bin/env bash
# Run EchelonTests for one configuration on a machine without a GPU (CI): scripts/ci-test.sh Debug|Release
# The GPU tests must run too, on Mesa's software renderer: fails if any test was skipped.

set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

export LIBGL_ALWAYS_SOFTWARE=1
GL=$(glxinfo -B 2>/dev/null | sed -nE 's/.*Max core profile version: ([0-9.]+).*/\1/p' || true)
echo "OpenGL: ${GL:-none}"
# Below 4.6 the GPU tests can't pass: leave them skipped, and fail for that at the end.
if [[ "$(printf '%s\n' "${GL:-0}" 4.6 | sort -V | head -1)" == 4.6 ]]; then export ECHELON_GPU_TESTS=1; fi

LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT
"bin/$1-linux-x86_64/EchelonTests/EchelonTests" --no-colors | tee "$LOG"
if ! grep -qE 'test cases:.*\| 0 skipped' "$LOG"; then
    echo "::error title=Tests skipped::Some tests did not run. OpenGL here: ${GL:-none}, the GPU tests need 4.6."
    exit 1
fi
