#!/usr/bin/env bash
# run_batch2.sh [--check] - the whole A2 measurement run, into a new folder
# data/raw/b2_<UTC time>/ (never overwrites). Git Bash on the test laptop,
# no elevation needed.
#
# Pre-checks (it refuses to start unless all hold):
#   - tracked files unmodified (the commit is recorded with the data),
#   - AC power,
#   - no start-up burst: total CPU load under 30% in 3 consecutive 2 s
#     samples, retried every 60 s for at most 10 minutes, then a loud error
#     (A1 concern 9: this laptop idles at 15-22%). Load during the run is
#     recorded per repetition (rule R7).
# Then three stages, all with seed 2002, so that a point's input is the
# same matrix in every stage (make_plans.py has the rules that link them):
#   1. tune.plan (E7)   -> tune.csv; winners.txt from it (rule R4)
#   2. main.plan        -> main.csv (E2-E6, E8)
#   3. refine.plan      -> refine.csv (crossover refinement, rule R5;
#                          skipped if the plan has no points)
# Every generated plan is kept next to its CSV, with meta.txt (commit, seed,
# plan hashes, uptime, free memory, processes, power, load, times) and the
# per-stage stderr logs. --check runs the pre-checks only.
set -euo pipefail
trap 'echo "run_batch2: stopped at line $LINENO: $BASH_COMMAND (exit $?)" >&2' ERR
check_only=0
case "${1:-}" in
  --check) check_only=1 ;;
  "") ;;
  *) echo "usage: run_batch2.sh [--check]" >&2; exit 2 ;;
esac
A2="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$A2"
B="$A2/build"
SEED=2002
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null || PY=python3
pwsh_() { powershell.exe -NoProfile -Command "$1" | tr -d '\r'; }
die() { echo "run_batch2: $*" >&2; exit 1; }

[ -z "$(git status --porcelain --untracked-files=no)" ] || die "tracked files modified; commit first"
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
  echo "topology: $("$B/a2bench.exe" info | head -n 1)"
} >"$meta"

stage() { # stage NAME: run $out/NAME.plan into $out/NAME.csv
  local n="$1"
  echo "plan $n: sha256 $(sha256sum "$out/$n.plan" | cut -d' ' -f1), $(grep -vc '^#' "$out/$n.plan") points" >>"$meta"
  "$B/a2bench.exe" estimate --plan "$out/$n.plan" | tail -n 1
  echo "run_batch2: $n ..."
  if ! "$B/a2bench.exe" sweep --plan "$out/$n.plan" --seed "$SEED" --out "$out/$n.csv" 2>"$out/$n.log"; then
    echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ) (FAILED in $n)" >>"$meta"
    tail -n 5 "$out/$n.log" >&2
    die "$n failed; see $out/$n.log"
  fi
  echo "$n end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
}
"$PY" scripts/make_plans.py tune "$out/tune.plan"
stage tune
"$PY" scripts/make_plans.py main "$out/tune.csv" "$out/main.plan" "$out/winners.txt"
sed 's/^/winner: /' "$out/winners.txt" >>"$meta"
stage main
"$PY" scripts/make_plans.py refine "$out/main.csv" "$out/refine.plan"
if grep -qv '^#' "$out/refine.plan"; then stage refine; else echo "refine: no sign change, no points" >>"$meta"; fi
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "run_batch2: done -> $out"
wc -l "$out"/*.csv
