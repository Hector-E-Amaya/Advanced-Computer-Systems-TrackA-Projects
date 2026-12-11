#!/usr/bin/env bash
# run_vtune.sh - E7 hardware counters for A4 (H10 and rule R6), into a new
# folder data/raw/vt_<UTC time>/. Must run ELEVATED (Git Bash started with
# "Run as administrator"): VTune refuses hardware events otherwise.
#
# Each measurement is one short `a4bench point` run under VTune, so every
# counter total belongs to one configuration. Each configuration is run
# twice, with --reps 2 and --reps 6. VTune also counts what the timed
# repetitions do not include (calibration, building and prefilling each
# repetition's table), so the processing uses the difference of the two
# runs: (count_6 - count_2) / (ops_6 - ops_2), with the operations taken
# from the two runs' CSV rows.
#
#   H10    striped lookup n = 1e4 at 1 and 4 threads; coarse lookup n = 1e4
#          at 4 threads; atomic counters 8 and 64 bytes apart on 2 cores
#          -> MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD per operation
#   R6     CPU_CLK_UNHALTED.THREAD / REF_TSC in every run (the clock
#          relative to the TSC at 1 vs 4 threads)
#   extra  (not in a hypothesis; to test the report's inferences 4.2 and
#          4.4) striped update n = 1e4 at 1 and 4 threads (bucket and node
#          lines); plain counters 8 and 64 bytes apart on SMT siblings
#          (MACHINE_CLEARS.MEMORY_ORDERING)
#
# Event names are checked one by one first; an event VTune rejects is
# dropped and listed in meta.txt. If no hardware event can be collected
# (for example because VBS hides the counters), H10 is "not testable"
# (HYPOTHESES R7) and the script exits 0.
# Raw VTune results go to build/vt/ (ignored by git); the per-run reports
# and a4bench CSVs go to the data folder.
# --only A,B collects only the runs whose names start with A or B.
set -uo pipefail
only=""
if [ "${1:-}" = "--only" ] && [ $# -eq 2 ]; then only="$2"
elif [ $# -gt 0 ]; then echo "usage: run_vtune.sh [--only PREFIX,...]" >&2; exit 2; fi
wanted() {
  [ -z "$only" ] && return 0
  local p
  IFS=, read -r -a ps <<<"$only"
  for p in "${ps[@]}"; do case "$1" in "$p"*) return 0 ;; esac; done
  return 1
}
A4="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$A4" || exit 1
B="$A4/build"
VT="${VTUNE:-/c/Program Files (x86)/Intel/oneAPI/vtune/latest/bin64/vtune.exe}"
# sample-after values: frequent events at the default scale, rare ones
# small enough that a run of about 1 s counts them (counts are multiples
# of the sample-after value)
CAND="CPU_CLK_UNHALTED.THREAD:sa=2000003 CPU_CLK_UNHALTED.REF_TSC:sa=2000003 INST_RETIRED.ANY:sa=2000003
MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD:sa=10007 MEM_LOAD_L3_HIT_RETIRED.XSNP_NO_FWD:sa=10007
MEM_LOAD_RETIRED.L3_MISS:sa=10007 MACHINE_CLEARS.MEMORY_ORDERING:sa=1009"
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
  [ -z "$only" ] || echo "only: $only"
  echo "start_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} >"$meta"

# 1. which events does VTune accept on this machine?
probe_pt="PROBE counter 64 atomic - - 1 spread"
EV=""
for e in $CAND; do
  if "$VT" -collect-with runsa -knob event-config="$e" -r "$res/probe_${e%%:*}" -- \
       "$B/a4bench.exe" point "$probe_pt" --reps 1 --min-ms 20 --out "$res/probe.csv" >"$res/probe_${e%%:*}.log" 2>&1; then
    EV="${EV:+$EV,}$e"
    echo "event ok: $e" >>"$meta"
  else
    echo "event rejected: $e (log: build/vt/$id/probe_${e%%:*}.log)" >>"$meta"
  fi
done
if [ -z "$EV" ]; then
  echo "result: NOT TESTABLE (R7): VTune collected no hardware event" >>"$meta"
  echo "run_vtune: counters not available; recorded as not testable in $meta"
  exit 0
fi
echo "events: $EV" >>"$meta"

ok=0
fail=0
collect() { # collect NAME "PLAN LINE": two runs, --reps 2 and --reps 6
  local name="$1" pt="$2" r
  wanted "$name" || return 0
  for r in 2 6; do
    if "$VT" -collect-with runsa -knob event-config="$EV" -r "$res/${name}_r$r" -- \
         "$B/a4bench.exe" point "$pt" --reps "$r" --seed 7 --out "$out/${name}_r$r.csv" \
         >"$out/${name}_r$r.vtune.log" 2>&1 &&
       "$VT" -report hw-events -r "$res/${name}_r$r" -group-by process -format csv \
         -csv-delimiter comma >"$out/${name}_r$r.events.csv" 2>>"$out/${name}_r$r.vtune.log"; then
      ok=$((ok + 1))
      echo "PASS ${name}_r$r"
    else
      fail=$((fail + 1))
      echo "FAIL ${name}_r$r (see $out/${name}_r$r.vtune.log)"
    fi
  done
}

collect H10_striped_lookup_1T "E7 tput lookup striped 1024 10000 1 spread"
collect H10_striped_lookup_4T "E7 tput lookup striped 1024 10000 4 spread"
collect H10_coarse_lookup_4T "E7 tput lookup coarse 1 10000 4 spread"
collect H10_atomic_8B_2c "E7 counter 8 atomic - - 2 spread"
collect H10_atomic_64B_2c "E7 counter 64 atomic - - 2 spread"
collect X_striped_update_1T "E7 tput update striped 1024 10000 1 spread"
collect X_striped_update_4T "E7 tput update striped 1024 10000 4 spread"
collect X_plain_8B_smt "E7 counter 8 plain - - 2 smt"
collect X_plain_64B_smt "E7 counter 64 plain - - 2 smt"
[ $((ok + fail)) -gt 0 ] || die "--only $only selected no run"
echo "end_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)" >>"$meta"
echo "result: $ok collected, $fail failed" >>"$meta"
echo "run_vtune: $ok collected, $fail failed -> $out"
[ "$fail" -eq 0 ]
