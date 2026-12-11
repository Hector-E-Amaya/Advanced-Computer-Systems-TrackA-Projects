#!/usr/bin/env bash
# run_vtune_all.sh - the one elevated step for the hardware counters still
# missing, run back to back (about 5 minutes):
#   A4 E7 (H10, clock ratio R6, and the report's 4.2 / 4.4 inferences):
#       A4-concurrent-data-structures/scripts/run_vtune.sh
#   A1 H13 per-placement page walks at N = 6144:
#       A1-os-cpu-features/scripts/run_vtune.sh --only H13
# Start Git Bash with "Run as administrator", on AC power, and leave the
# laptop alone until it prints "run_vtune_all: done". Each script writes its
# own data/raw/vt_<time>/ folder; nothing is committed.
set -uo pipefail
R="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
bash "$R/A4-concurrent-data-structures/scripts/run_vtune.sh"
a4=$?
bash "$R/A1-os-cpu-features/scripts/run_vtune.sh" --only H13
a1=$?
echo "run_vtune_all: done (A4 exit $a4, A1 H13 exit $a1)"
[ "$a4" = 0 ] && [ "$a1" = 0 ]
