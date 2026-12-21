#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
export CFFIXED_USER_HOME="$PWD/.work/testhome"
export HOME="$CFFIXED_USER_HOME"
export MPVDESKTOP_TEST_DIR="$PWD/.work/smoke"
mkdir -p "$CFFIXED_USER_HOME" "$MPVDESKTOP_TEST_DIR"
cmake --build build -j4 > .work/rebuild.log 2>&1 || { tail -20 .work/rebuild.log; exit 1; }
ctest --test-dir build --output-on-failure
exec build/etherMPV.app/Contents/MacOS/etherMPV "$@"
