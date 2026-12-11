#!/usr/bin/env bash
# run_mid.sh RAW_DIR - the middle-size extension: the main plan measured
# lookups, latency and builds at N1 and N3 only (REPORT limitations). This
# measures the same E3 lookup / latency and E6 build points at N2 =
# 3,984,588 keys (make_plans.py mid, 56 points, about 1.5 minutes), with
# RAW_DIR's seed and the current committed code, and adds to RAW_DIR
# (nothing there is changed):
#   mid.plan / mid.csv / mid.log / mid_meta.txt
# These points extend the size sweep; they are not used for any verdict
# (the hypotheses were written for N1 and N3). Pre-checks: those of
# run_batch2.sh --check (committed code, AC power, quiet machine).
set -euo pipefail
trap 'echo "run_mid: stopped at line $LINENO: $BASH_COMMAND (exit $?)" >&2' ERR
die() { echo "run_mid: $*" >&2; exit 1; }
[ $# = 1 ] || { echo "usage: run_mid.sh RAW_DIR" >&2; exit 2; }
A3="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
raw="$(cd "$1" && pwd)"
cd "$A3"
B="$A3/build"
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null || PY=python3
pwsh_() { powershell.exe -NoProfile -Command "$1" | tr -d '\r'; }
[ -f "$raw/run.csv" ] && [ -f "$raw/meta.txt" ] || die "$raw is not a run_batch2.sh folder"
[ ! -e "$raw/mid.csv" ] || die "$raw/mid.csv exists"
seed=$(sed -n 's/^seed: //p' "$raw/meta.txt")
bash scripts/run_batch2.sh --check
meta="$raw/mid_meta.txt"
{
  echo "middle-size extension of: $(basename "$raw") (commit $(sed -n 's/^commit: //p' "$raw/meta.txt"))"
  echo "commit: $(git rev-parse HEAD)"
  echo "seed: $seed"
  echo "start_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "uptime: $(pwsh_ '((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).ToString()')"
  echo "free_kb: $(pwsh_ '(Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory')"
  echo "processes: $(pwsh_ '(Get-Process).Count')"
} >"$meta"
"$PY" scripts/make_plans.py mid "$raw/mid.plan"
echo "plan mid: sha256 $(sha256sum "$raw/mid.plan" | cut -d' ' -f1), $(grep -vc '^#' "$raw/mid.plan") points" >>"$meta"
if ! "$B/a3bench.exe" sweep --plan "$raw/mid.plan" --seed "$seed" --out "$raw/mid.csv" 2>"$raw/mid.log"; then
  echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ) (FAILED)" >>"$meta"
  tail -n 5 "$raw/mid.log" >&2
  die "failed; see $raw/mid.log"
fi
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "run_mid: done"
wc -l "$raw/mid.csv"
