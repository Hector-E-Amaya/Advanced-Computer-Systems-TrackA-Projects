#!/usr/bin/env bash
# run_batch2.sh [--check] [--plans A,B] - run every A1 measurement sweep once, into a new folder
# data/raw/b2_<UTC time>/ (never overwrites). Git Bash on the test laptop.
#
# Before measuring it checks, and refuses to start unless:
#   - the working tree is clean (the commit is recorded with the data),
#   - the boot-time large-page pool is held (lp_holder status OK),
#   - the laptop is on AC power,
#   - no start-up burst: total CPU load under 30% in 3 consecutive 2 s
#     samples. This laptop idles at 15-22% total (Windows services,
#     measured 2026-12-11, AI-USE concern 9), so 30% only excludes bursts
#     such as search indexing after boot (40-90%). It retries every 60 s for
#     at most 10 minutes, then stops with an error; it never waits forever.
#     Background load during the run is recorded per repetition (rule 9).
# Then it runs the four plans in plans/ with fixed seeds, one a1bench sweep
# per plan, and writes meta.txt (commit, seeds, uptime, free memory, power,
# pool, start/end times) next to the CSVs and the per-plan stderr logs.
# --check runs the pre-checks only and measures nothing.
# --plans runs only the named plans (each with its fixed seed below), e.g.
# --plans m1_h1_rerun for the H1 rerun after B1-11.
# --h8 also records H8 late in the session: the largest single 2 MiB-page
# buffer and the number of separate 2 MiB pages Windows itself can supply
# (pool disabled, A1_POOL_NAME=none), up to 1024 MiB, into h8_maxalloc.csv.
set -euo pipefail
# Never stop silently (B2-1): name the failing line and command.
trap 'echo "run_batch2: stopped at line $LINENO: $BASH_COMMAND (exit $?)" >&2' ERR
check_only=0
only=""
h8=0
usage() { echo "usage: run_batch2.sh [--check] [--plans A,B] [--h8]" >&2; exit 2; }
while [ $# -gt 0 ]; do
  case "$1" in
    --check) check_only=1; shift ;;
    --plans) [ $# -ge 2 ] || usage; only="$2"; shift 2 ;;
    --h8) h8=1; shift ;;
    *) usage ;;
  esac
done
A1="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$A1"
B="$A1/build"
PLANS=(m1_smt e2a_tlb e2b_ws interaction)
SEEDS=(1001 1002 1003 1004)
declare -A SEED_OF=([m1_smt]=1001 [e2a_tlb]=1002 [e2b_ws]=1003 [interaction]=1004 [m1_h1_rerun]=1001
  [e2a_2m_ext]=1005 [rule9_rerun]=1006 [e2a_repeat]=1007)
if [ -n "$only" ]; then
  PLANS=(); SEEDS=()
  IFS=, read -r -a sel <<<"$only"
  for p in "${sel[@]}"; do
    [ -n "${SEED_OF[$p]:-}" ] && [ -f "plans/$p.plan" ] || { echo "run_batch2: unknown plan $p" >&2; exit 2; }
    PLANS+=("$p"); SEEDS+=("${SEED_OF[$p]}")
  done
fi
pwsh_() { powershell.exe -NoProfile -Command "$1" | tr -d '\r'; }
die() { echo "run_batch2: $*" >&2; exit 1; }

[ -z "$(git status --porcelain --untracked-files=no)" ] || die "tracked files modified; commit first"
bash scripts/build.sh >/dev/null
hs="${ProgramData:-C:/ProgramData}/A1LargePagePool/status.txt"
if ! grep -qs '^OK ' "$hs"; then die "large-page holder not OK ($hs); see README"; fi
src=$("$B/a1bench.exe" maxalloc --max-mib 2 | sed -n '2s/^[^"]*"\([^"]*\)".*/\1/p')
case "$src" in "shared pool "*) ;; *) die "large pages not from the shared pool: $src" ;; esac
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
[ "$quiet" = 1 ] || die "CPU load stayed at or above ${LOAD_MAX}% for 10 minutes (last: $loads); find the busy process in Task Manager and rerun"
if [ "$check_only" = 1 ]; then echo "run_batch2: pre-checks passed (large pages: $src; AC power)"; exit 0; fi

id="b2_$(date -u +%Y%m%dT%H%M%SZ)"
out="data/raw/$id"
[ ! -e "$out" ] || die "$out exists"
mkdir -p "$out"
meta="$out/meta.txt"
{
  echo "run: $id"
  echo "commit: $(git rev-parse HEAD)"
  echo "start_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "uptime: $(pwsh_ '((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).ToString()')"
  echo "free_kb: $(pwsh_ '(Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory')"
  echo "processes: $(pwsh_ '(Get-Process).Count')"
  echo "power: AC (BatteryStatus=$power)"
  echo "elevated: $(pwsh_ '([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)')"
  echo "large_pages: $src"
  echo "holder: $(cat "$hs")"
  echo "load_before: $loads"
  for i in "${!PLANS[@]}"; do echo "plan ${PLANS[$i]}: seed ${SEEDS[$i]}, sha256 $(sha256sum "plans/${PLANS[$i]}.plan" | cut -d' ' -f1)"; done
} >"$meta"

for i in "${!PLANS[@]}"; do
  p="${PLANS[$i]}"
  echo "run_batch2: $p ..."
  if ! "$B/a1bench.exe" sweep --plan "plans/$p.plan" --seed "${SEEDS[$i]}" \
       --out "$out/$p.csv" 2>"$out/$p.log"; then
    echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ) (FAILED in $p)" >>"$meta"
    die "$p failed; see $out/$p.log"
  fi
done
if [ "$h8" = 1 ]; then
  echo "run_batch2: h8 maxalloc (pool disabled) ..."
  { A1_POOL_NAME=none "$B/a1bench.exe" maxalloc --max-mib 1024
    A1_POOL_NAME=none "$B/a1bench.exe" maxalloc --chunks --max-mib 1024 | tail -n +2; } >"$out/h8_maxalloc.csv"
  echo "h8: uptime $(pwsh_ '((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).ToString()')" >>"$meta"
fi
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "run_batch2: done -> $out"
wc -l "$out"/*.csv
