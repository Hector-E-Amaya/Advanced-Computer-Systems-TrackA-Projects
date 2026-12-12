#!/usr/bin/env bash
# test_process.sh - checks for scripts/process.py (Batch 3).
#   1. it runs on the committed raw data and reproduces data/processed byte for
#      byte (HYPOTHESES.md rule 11), into a scratch copy, never over the real one
#   2. a raw folder that holds h8_maxalloc.csv (another CSV header) is read without
#      error (B3-3), and an unknown CSV header stops it with an error
# Needs python (3.8+). Prints PASS/FAIL and "test_process: N/N passed".
set -uo pipefail
A1="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PY="${PYTHON:-$(command -v python3 || command -v python)}"
W="$A1/build/tmp_process"
pass=0; total=0
ok() { total=$((total + 1)); pass=$((pass + 1)); echo "PASS $1"; }
no() { total=$((total + 1)); echo "FAIL $1"; }
rm -rf "$W"; mkdir -p "$W/a/data" "$W/a/scripts"
cp -r "$A1/data/raw" "$W/a/data/raw"
cp "$A1/scripts/process.py" "$W/a/scripts/"
if "$PY" "$W/a/scripts/process.py" "$W/a" >"$W/out1.txt" 2>&1; then ok "process.py runs on the raw data"; else no "process.py runs on the raw data"; cat "$W/out1.txt"; fi
if [ -d "$A1/data/processed" ] && [ -n "$(ls "$A1/data/processed" 2>/dev/null)" ]; then
  if diff -r -x .gitkeep "$A1/data/processed" "$W/a/data/processed" >"$W/diff.txt"; then ok "committed data/processed reproduces byte for byte"
  else no "committed data/processed reproduces byte for byte"; head -n 20 "$W/diff.txt"; fi
fi
cp -r "$W/a/data/processed" "$W/p1"
"$PY" "$W/a/scripts/process.py" "$W/a" >/dev/null 2>&1
if diff -r "$W/p1" "$W/a/data/processed" >/dev/null; then ok "two runs give the same bytes"; else no "two runs give the same bytes"; fi
# fixture: a b2 folder with only h8_maxalloc.csv must be accepted
mkdir -p "$W/a/data/raw/b2_29991231T000000Z"
printf 'mode,size_mib,result,avail_mib_before,source,detail\nsingle,2,PASS,100,"x",verified 2097152 bytes\n' \
  >"$W/a/data/raw/b2_29991231T000000Z/h8_maxalloc.csv"
if "$PY" "$W/a/scripts/process.py" "$W/a" >/dev/null 2>&1; then ok "h8_maxalloc.csv in a raw folder is accepted (B3-3)"; else no "h8_maxalloc.csv in a raw folder is accepted (B3-3)"; fi
printf 'a,b\n1,2\n' >"$W/a/data/raw/b2_29991231T000000Z/other.csv"
if "$PY" "$W/a/scripts/process.py" "$W/a" >"$W/out2.txt" 2>&1; then no "unknown CSV header is refused"
else grep -q "unknown CSV header" "$W/out2.txt" && ok "unknown CSV header is refused" || no "unknown CSV header is refused (wrong error)"; fi
if "$PY" "$A1/scripts/results_tables.py" "$A1" --check >/dev/null; then ok "reports/RESULTS_TABLES.md matches data/processed/"
else no "reports/RESULTS_TABLES.md matches data/processed/ (rerun scripts/results_tables.py)"; fi
echo "test_process: $pass/$total passed"
[ "$pass" -eq "$total" ]
