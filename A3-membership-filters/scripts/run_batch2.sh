#!/usr/bin/env bash
# run_batch2.sh [--check] - the whole A3 measurement run, into a new folder
# data/raw/b2_<UTC time>/ (never overwrites). Git Bash on the test laptop,
# no elevation needed. Same pre-checks as A2's run_batch2.sh:
#   - no tracked file modified anywhere, and nothing modified or untracked
#     under src/, scripts/ or tests/ (the commit is recorded with the data;
#     untracked files elsewhere, such as env.txt, are allowed),
#   - AC power,
#   - total CPU load under 30% in 3 consecutive 2 s samples, retried every
#     60 s for at most 10 minutes, then a loud error.
# Stages, all with seed 3003:
#   1. run.plan   -> run.csv   (make_plans.py: E2-E6, 163 points)
#   2. rerun.plan -> rerun.csv (rule R9: the points whose rows were all
#                               busy-flagged; skipped if none)
# meta.txt records commit, seed, plan hashes, uptime, free memory,
# processes, power, load and times; stderr goes to run.log / rerun.log.
set -euo pipefail
trap 'echo "run_batch2: stopped at line $LINENO: $BASH_COMMAND (exit $?)" >&2' ERR
check_only=0
case "${1:-}" in
  --check) check_only=1 ;;
  "") ;;
  *) echo "usage: run_batch2.sh [--check]" >&2; exit 2 ;;
esac
A3="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$A3"
B="$A3/build"
SEED=3003
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null || PY=python3
pwsh_() { powershell.exe -NoProfile -Command "$1" | tr -d '\r'; }
die() { echo "run_batch2: $*" >&2; exit 1; }

[ -z "$(git status --porcelain --untracked-files=no)" ] || die "tracked files modified; commit first"
[ -z "$(git status --porcelain -- src scripts tests)" ] || die "A3 code not committed; commit first"
bash scripts/build.sh >/dev/null
power=$(pwsh_ '(Get-CimInstance Win32_Battery | Select-Object -First 1).BatteryStatus')
[ "$power" = 2 ] || die "not on AC power (Win32_Battery.BatteryStatus=$power, need 2)"
quiet=0
LOAD_MAX=30
for try in $(seq 1 10); do
  loads=$(pwsh_ "Get-Counter '\\Processor(_total)\\% Processor Time' -SampleInterval 2 -MaxSamples 3 | % { [int]\$_.CounterSamples[0].CookedValue }" | tr '\n' ' ')
  echo "load check $try: $loads"
  if awk -v l="$loads" -v m="$LOAD_MAX" 'BEGIN { n = split(l, a, " "); for (i = 1; i <= n; i++) if (a[i] >= m) exit 1; exit !(n == 3) }'; then
    quiet=1; break
  fi
  if [ "$try" -lt 10 ]; then sleep 60; fi
done
[ "$quiet" = 1 ] || die "CPU load stayed at or above ${LOAD_MAX}% for 10 minutes (last: $loads)"
if [ "$check_only" = 1 ]; then echo "run_batch2: pre-checks passed (AC power, load $loads)"; exit 0; fi

id="b2_$(date -u +%Y%m%dT%H%M%SZ)"
out="data/raw/$id"
[ ! -e "$out" ] || die "$out exists"
mkdir -p "$out"
meta="$out/meta.txt"
{
  echo "run: $id"
  echo "commit: $(git rev-parse HEAD)"
  echo "seed: $SEED"
  echo "start_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "uptime: $(pwsh_ '((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).ToString()')"
  echo "free_kb: $(pwsh_ '(Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory')"
  echo "processes: $(pwsh_ '(Get-Process).Count')"
  echo "power: AC (BatteryStatus=$power)"
  echo "load_before: $loads"
} >"$meta"

stage() { # stage NAME: run $out/NAME.plan into $out/NAME.csv
  local n="$1"
  echo "plan $n: sha256 $(sha256sum "$out/$n.plan" | cut -d' ' -f1), $(grep -vc '^#' "$out/$n.plan") points" >>"$meta"
  "$B/a3bench.exe" estimate --plan "$out/$n.plan" | tail -n 1
  echo "run_batch2: $n ..."
  if ! "$B/a3bench.exe" sweep --plan "$out/$n.plan" --seed "$SEED" --out "$out/$n.csv" 2>"$out/$n.log"; then
    echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ) (FAILED in $n)" >>"$meta"
    tail -n 5 "$out/$n.log" >&2
    die "$n failed; see $out/$n.log"
  fi
  echo "$n end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
}
"$PY" scripts/make_plans.py "$out/run.plan"
stage run
"$PY" scripts/make_plans.py rerun "$out/run.csv" "$out/run.plan" "$out/rerun.plan"
if grep -qv '^#' "$out/rerun.plan"; then stage rerun; else echo "rerun: no load-hit points" >>"$meta"; fi
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "run_batch2: done -> $out"
wc -l "$out"/*.csv
