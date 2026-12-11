#!/usr/bin/env bash
# rerun_build.sh RAW_DIR - gate finding B3-6 (reports/AI-USE.md): the E6
# build times of RAW_DIR included the Bloom parameter search (~0.2 s per
# build). With that fixed in src/a3bench.c, measure every E6 build point
# of RAW_DIR again, same plan lines and seed, and add to RAW_DIR (nothing
# there is changed):
#   build_fix.plan / build_fix.csv / build_fix.log / build_fix_meta.txt
# process.py then uses build_fix.csv for every E6 build point instead of
# run.csv's rows (all of them, whatever they show). Pre-checks: those of
# run_batch2.sh --check (committed code, AC power, quiet machine).
set -euo pipefail
trap 'echo "rerun_build: stopped at line $LINENO: $BASH_COMMAND (exit $?)" >&2' ERR
die() { echo "rerun_build: $*" >&2; exit 1; }
[ $# = 1 ] || { echo "usage: rerun_build.sh RAW_DIR" >&2; exit 2; }
A3="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
raw="$(cd "$1" && pwd)"
cd "$A3"
B="$A3/build"
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null || PY=python3
pwsh_() { powershell.exe -NoProfile -Command "$1" | tr -d '\r'; }
[ -f "$raw/run.csv" ] && [ -f "$raw/meta.txt" ] || die "$raw is not a run_batch2.sh folder"
[ ! -e "$raw/build_fix.csv" ] || die "$raw/build_fix.csv exists"
seed=$(sed -n 's/^seed: //p' "$raw/meta.txt")
bash scripts/run_batch2.sh --check
meta="$raw/build_fix_meta.txt"
{
  echo "build rerun of: $(basename "$raw") (commit $(sed -n 's/^commit: //p' "$raw/meta.txt"))"
  echo "commit: $(git rev-parse HEAD)"
  echo "seed: $seed"
  echo "start_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "uptime: $(pwsh_ '((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).ToString()')"
  echo "free_kb: $(pwsh_ '(Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory')"
  echo "processes: $(pwsh_ '(Get-Process).Count')"
} >"$meta"
"$PY" scripts/make_plans.py build "$raw/run.plan" "$raw/build_fix.plan"
echo "plan build_fix: sha256 $(sha256sum "$raw/build_fix.plan" | cut -d' ' -f1), $(grep -vc '^#' "$raw/build_fix.plan") points" >>"$meta"
if ! "$B/a3bench.exe" sweep --plan "$raw/build_fix.plan" --seed "$seed" --out "$raw/build_fix.csv" 2>"$raw/build_fix.log"; then
  echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ) (FAILED)" >>"$meta"
  tail -n 5 "$raw/build_fix.log" >&2
  die "failed; see $raw/build_fix.log"
fi
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "rerun_build: done"
wc -l "$raw/build_fix.csv"
