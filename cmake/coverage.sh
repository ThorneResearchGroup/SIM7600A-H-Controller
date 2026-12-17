#!/bin/sh
# Report line and branch coverage for non-UI C. Exit non-zero below 100%.
# Sanitizer builds must not be used for this report. Point it at a
# -DSIM7600_COVERAGE=ON -DSIM7600_SANITIZERS=OFF tree, and use the gcov that
# matches the compiler (gcov-14 with gcc-14 on this machine).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
BUILD=${1:-/tmp/sim7600-cov2}
GCOVR=${GCOVR:-"$HOME/.local/bin/gcovr"}
GCOV=${GCOV:-gcov-14}
exec "$GCOVR" "$BUILD" -r "$ROOT" \
    --gcov-executable "$GCOV" \
    --filter "$ROOT/src/core" \
    --filter "$ROOT/src/platform" \
    --fail-under-line 100 \
    --fail-under-branch 100 \
    --txt --print-summary
