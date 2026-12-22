#!/usr/bin/env bash
# coverage.sh: run the native unit tests instrumented for gcov and report
# line, function and branch coverage of the library's own code in src/. The
# ESP32 adapters (src/wireless_can/esp32/, compiled only for the chip) and
# test/ are left out.
#
# Usage:
#   scripts/coverage.sh                  # HTML report and summary in coverage/
#   scripts/coverage.sh --fail-under 80  # also fail if line coverage is under 80 %
#
# CI runs it with --fail-under 80. The floor catches regressions; it isn't a
# target, and changing it is Jessica's call (AGENTS.md, "Testing").
#
# Needs gcovr (pip install gcovr). Uses env:native-coverage (platformio.ini).
set -euo pipefail

cd "$(dirname "$0")/.."

fail_under=""
if [[ "${1:-}" == "--fail-under" ]]; then
    fail_under="${2:?--fail-under needs a percentage}"
fi

if ! command -v gcovr >/dev/null 2>&1; then
    echo "gcovr not found: install it with pip install gcovr" >&2
    exit 1
fi

rm -rf .pio/build/native-coverage coverage
pio test -e native-coverage

mkdir -p coverage
gcovr_args=(
    --root .
    --object-directory .pio/build/native-coverage
    --filter 'src/'
    --exclude 'src/wireless_can/esp32/'
    --print-summary
    --html-details coverage/index.html
    --xml coverage/coverage.xml
)
if [[ -n "$fail_under" ]]; then
    gcovr_args+=(--fail-under-line "$fail_under")
fi

gcovr "${gcovr_args[@]}"
echo "HTML report: coverage/index.html"
