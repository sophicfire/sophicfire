#!/bin/sh
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card 56A (docs/commands/batch56_plan.md): the opt-in bench run. Speed limits in the tests are runaway guards in the
# everyday run (tests/timing.h); here, with DNURBS_BENCH=1, they hold at the idle machine's numbers (still stretched
# by the load, so run it on a quiet machine to compare numbers). Runs the core tests that time something (the ones in
# files that use tests/timing.h) and the panel tests.
#
#   tools/bench/run_bench.sh <dnurbs_tests> <dnurbs_panel_tests>      (or: ninja bench)
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
core=${1:-"$here/build/dnurbs_tests"}
panel=${2:-"$here/build/dnurbs_panel_tests"}
list=$(mktemp -t sf_bench_names)
for f in "$here"/tests/test_*.cpp; do
    if grep -q '"timing.h"' "$f"; then
        sed -n 's/^TEST(\([A-Za-z0-9_]*\)).*/\1/p' "$f"
    fi
done | sort -u > "$list"
echo "bench: $(wc -l < "$list" | tr -d ' ') timed core tests"
out=$(mktemp -t sf_bench_out)
status=0
DNURBS_BENCH=1 DNURBS_TEST_NAMES="$list" "$core" > "$out" 2>&1 || status=1
grep -E "^FAIL|^  bench|^  slow|FAIL |checks," "$out"
DNURBS_BENCH=1 "$panel" > "$out" 2>&1 || status=1
grep -E "FAIL|checks|failed" "$out"
rm -f "$list" "$out"
exit $status
