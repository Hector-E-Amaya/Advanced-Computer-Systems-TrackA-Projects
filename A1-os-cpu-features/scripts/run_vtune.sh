#!/usr/bin/env bash
# run_vtune.sh - hardware counters for A1 (H10 and rule 10), into a new
# folder data/raw/vt_<UTC time>/. Must run ELEVATED (Git Bash started with
# "Run as administrator"): VTune refuses hardware events otherwise.
#
# Each measurement is its own short a1bench run under VTune, so every
# counter total belongs to one configuration:
#   H10:     E2a 4 KiB one-line-per-page chase at N = 64, 512, 1024, 1536,
#            8192, and the packed 2 MiB control at N = 8192
#            -> page walks and STLB hits per retired load (each chase step
#               is one load, and calibration runs are counted too, so the
#               ratio uses loads, not the CSV access count)
#   rule 10: each M1 kernel alone / sibling / other
#            -> CPU_CLK_UNHALTED.THREAD / REF_TSC = frequency relative to
#               the TSC, so a frequency drop is not read as interference
# If VTune cannot collect (for example because VBS hides the counters),
# this is recorded as "not testable" (rule 11) and the script exits 0.
# Raw VTune results go to build/vt/ (ignored by git); the per-run CSV
# reports and a1bench CSVs go to the data folder.
# --only A,B collects only the runs whose names start with A or B (e.g.
# --only R10_fma_tp for the rerun after B1-11, or --only H13 for the
# per-placement page-walk counters at N = 6144); the counters-work probe
# then is the first selected run.
set -uo pipefail
only=""
if [ "${1:-}" = "--only" ] && [ $# -eq 2 ]; then only="$2"
elif [ $# -gt 0 ]; then echo "usage: run_vtune.sh [--only PREFIX,...]" >&2; exit 2; fi
wanted() { # wanted NAME: selected by --only (all when --only is not given)
  [ -z "$only" ] && return 0
  local p
  IFS=, read -r -a ps <<<"$only"
  for p in "${ps[@]}"; do case "$1" in "$p"*) return 0 ;; esac; done
  return 1
}
A1="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$A1" || exit 1
B="$A1/build"
VT="${VTUNE:-/c/Program Files (x86)/Intel/oneAPI/vtune/latest/bin64/vtune.exe}"
EV="CPU_CLK_UNHALTED.THREAD,CPU_CLK_UNHALTED.REF_TSC,INST_RETIRED.ANY,DTLB_LOAD_MISSES.WALK_COMPLETED,DTLB_LOAD_MISSES.STLB_HIT,MEM_INST_RETIRED.ALL_LOADS"
die() { echo "run_vtune: $*" >&2; exit 1; }

admin=$(powershell.exe -NoProfile -Command '([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)' | tr -d '\r')
[ "$admin" = True ] || die "not elevated: start Git Bash with Run as administrator"
[ -x "$VT" ] || die "VTune not found at $VT (set VTUNE=path)"
[ -z "$(git status --porcelain --untracked-files=no)" ] || die "tracked files modified; commit first"
bash scripts/build.sh >/dev/null || die "build failed"

id="vt_$(date -u +%Y%m%dT%H%M%SZ)"
out="data/raw/$id"
res="$B/vt/$id"
mkdir -p "$out" "$res"
meta="$out/meta.txt"
{
  echo "run: $id"
  echo "commit: $(git rev-parse HEAD)"
  echo "vtune: $("$VT" -version 2>&1 | tr -d '\r' | head -n 1)"
  echo "events: $EV"
  [ -z "$only" ] || echo "only: $only"
  echo "start_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} >"$meta"

ok=0
fail=0
collect() { # collect NAME a1bench-run-options...
  local name="$1"
  shift
  wanted "$name" || return 0
  if "$VT" -collect-with runsa -knob event-config="$EV" -r "$res/$name" -- \
       "$B/a1bench.exe" run --exp "$name" "$@" --reps 3 --seed 7 --out "$out/$name.csv" \
       >"$out/$name.vtune.log" 2>&1 &&
     "$VT" -report hw-events -r "$res/$name" -group-by process -format csv \
       -csv-delimiter comma >"$out/$name.events.csv" 2>>"$out/$name.vtune.log"; then
    ok=$((ok + 1))
    echo "PASS $name"
  else
    fail=$((fail + 1))
    echo "FAIL $name (see $out/$name.vtune.log)"
    return 1
  fi
}

# First collection decides whether counters work at all.
if [ -z "$only" ] && ! collect H10_4k_n64 --kernel chase --configs 4k:page --n 64 --places alone; then
  { echo "result: NOT TESTABLE (rule 11): VTune could not collect hardware events"
    sed -n '1,20p' "$out/H10_4k_n64.vtune.log"; } >>"$meta"
  echo "run_vtune: counters not available; recorded as not testable in $meta"
  exit 0
fi
for n in 512 1024 1536 8192; do
  collect "H10_4k_n$n" --kernel chase --configs 4k:page --n "$n" --places alone
done
collect H10_2mpacked_n8192 --kernel chase --configs 2m:packed --n 8192 --places alone
for p in alone sibling other; do
  collect "R10_fma_tp_$p" --kernel fma_tp --places "$p"
  collect "R10_fma_lat_$p" --kernel fma_lat --places "$p"
  collect "R10_chase64M_$p" --kernel chase --configs 2m:packed --bytes 64M --places "$p"
  collect "R10_stream64M_$p" --kernel stream --configs 4k --bytes 64M --places "$p"
done
# H13 follow-up (A1 report 4.7, closing audit): at N = 6144 the 4 KiB
# chase slows almost as much with a co-runner on another core as with
# its SMT sibling. Per placement, count page walks, cycles with a walk
# active and L3 misses. The victim is the main thread and the co-runner
# a second thread of the same process, so a per-thread report is written
# as well as the per-process one; if VTune cannot group by thread, the
# collection is kept in build/vt and can be reported again.
EV13="$EV"
if wanted H13; then
  for e in DTLB_LOAD_MISSES.WALK_ACTIVE MEM_LOAD_RETIRED.L3_MISS; do
    # keep an extra event only if VTune accepts it on this machine
    if "$VT" -collect-with runsa -knob event-config="$e" -r "$res/probe_$e" -- \
         "$B/a1bench.exe" run --exp probe --kernel chase --configs 4k:page --n 64 --places alone \
         --reps 1 --seed 7 --out "$res/probe.csv" >"$res/probe_$e.log" 2>&1; then
      EV13="$EV13,$e"
      echo "H13 event ok: $e" >>"$meta"
    else
      echo "H13 event rejected: $e (log: build/vt/$id/probe_$e.log)" >>"$meta"
    fi
  done
fi
for p in alone sibling other; do
  name="H13_4k_n6144_$p"
  wanted "$name" || continue
  if "$VT" -collect-with runsa -knob event-config="$EV13" -r "$res/$name" -- \
       "$B/a1bench.exe" run --exp "$name" --kernel chase --configs 4k:page --n 6144 --places "$p" \
       --reps 3 --seed 7 --out "$out/$name.csv" >"$out/$name.vtune.log" 2>&1 &&
     "$VT" -report hw-events -r "$res/$name" -group-by process -format csv \
       -csv-delimiter comma >"$out/$name.events.csv" 2>>"$out/$name.vtune.log"; then
    ok=$((ok + 1))
    echo "PASS $name"
    "$VT" -report hw-events -r "$res/$name" -group-by thread -format csv -csv-delimiter comma \
      >"$out/$name.threads.csv" 2>>"$out/$name.vtune.log" || echo "note: $name: no per-thread report (see log)"
  else
    fail=$((fail + 1))
    echo "FAIL $name (see $out/$name.vtune.log)"
  fi
done
[ $((ok + fail)) -gt 0 ] || die "--only $only selected no run"
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "result: $ok collected, $fail failed" >>"$meta"
echo "run_vtune: $ok collected, $fail failed -> $out"
[ "$fail" -eq 0 ]
