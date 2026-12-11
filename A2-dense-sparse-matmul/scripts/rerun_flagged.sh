#!/usr/bin/env bash
# rerun_flagged.sh RAW_DIR - gate finding G2-1 (reports/AI-USE.md): measure
# once more every point of RAW_DIR whose repetitions were ALL busy-flagged
# (rule R7), with the same seed, plan lines and kernel code, and add the
# result to RAW_DIR as new files (nothing there is changed):
#   rerun.plan / rerun.csv / rerun.log   the load-hit points
#   refine2.plan [/ .csv / .log]         R5 lines that the merged medians
#                                        add (usually none)
#   rerun_meta.txt                       commit, conditions, times
# The rule fixed before the rerun: a rerun point replaces the original
# point in the analysis whatever its result (process.py); both are kept in
# data/processed/g2_rerun.csv. The pre-checks are run_batch2.sh --check
# (clean tree, AC power, quiet machine); the source must be unchanged since
# the commit that made RAW_DIR.
set -euo pipefail
trap 'echo "rerun_flagged: stopped at line $LINENO: $BASH_COMMAND (exit $?)" >&2' ERR
die() { echo "rerun_flagged: $*" >&2; exit 1; }
[ $# = 1 ] || { echo "usage: rerun_flagged.sh RAW_DIR" >&2; exit 2; }
A2="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
raw="$(cd "$1" && pwd)"
cd "$A2"
B="$A2/build"
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null || PY=python3
pwsh_() { powershell.exe -NoProfile -Command "$1" | tr -d '\r'; }

[ -f "$raw/main.csv" ] && [ -f "$raw/meta.txt" ] || die "$raw is not a run_batch2.sh folder"
[ ! -e "$raw/rerun.csv" ] || die "$raw/rerun.csv exists (one rerun per run)"
run_commit=$(sed -n 's/^commit: //p' "$raw/meta.txt")
seed=$(sed -n 's/^seed: //p' "$raw/meta.txt")
git diff --quiet "$run_commit" HEAD -- src scripts/build.sh ||
  die "src/ or build.sh changed since $run_commit; the rerun would measure other code"
bash scripts/run_batch2.sh --check

meta="$raw/rerun_meta.txt"
{
  echo "rerun of: $(basename "$raw") (commit $run_commit)"
  echo "commit: $(git rev-parse HEAD)"
  echo "seed: $seed"
  echo "start_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "uptime: $(pwsh_ '((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).ToString()')"
  echo "free_kb: $(pwsh_ '(Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory')"
  echo "processes: $(pwsh_ '(Get-Process).Count')"
} >"$meta"
stage() { # stage NAME
  local n="$1"
  echo "plan $n: sha256 $(sha256sum "$raw/$n.plan" | cut -d' ' -f1), $(grep -vc '^#' "$raw/$n.plan") points" >>"$meta"
  echo "rerun_flagged: $n ..."
  if ! "$B/a2bench.exe" sweep --plan "$raw/$n.plan" --seed "$seed" --out "$raw/$n.csv" 2>"$raw/$n.log"; then
    echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ) (FAILED in $n)" >>"$meta"
    tail -n 5 "$raw/$n.log" >&2
    die "$n failed; see $raw/$n.log"
  fi
  echo "$n end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
}
"$PY" scripts/make_plans.py rerun "$raw" "$raw/rerun.plan"
grep -qv '^#' "$raw/rerun.plan" || { echo "rerun: no load-hit points" >>"$meta"; echo "rerun_flagged: nothing to rerun"; exit 0; }
stage rerun
"$PY" scripts/make_plans.py refine2 "$raw" "$raw/refine2.plan"
if grep -qv '^#' "$raw/refine2.plan"; then stage refine2; else echo "refine2: no new sign change" >>"$meta"; fi
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "rerun_flagged: done"
wc -l "$raw"/rerun.csv
