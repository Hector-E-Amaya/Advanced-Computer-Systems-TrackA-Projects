#!/usr/bin/env bash
# test.sh - every A1 Batch 1 check, then the mutation check.
#
#   1. build (warnings are errors)
#   2. test_chase (portable: chase layouts, cycles, kernels)
#   3. Windows only: test_win (topology vs env.txt, pinning, large pages,
#      per-CPU times) and a1bench smoke tests (argument errors, group runs,
#      CSV invariants, append, seed determinism, no rows on failure,
#      maxalloc)
#   4. mutants: each deliberate bug is built and must make its test fail
#      (MUTANT_FMA_SAME_INIT is checked right after test_chase, on the
#      generated code of fma_tp)
#
# --quick reruns only what depends on the runner and on large pages:
# test_win, the a1bench checks and the MUTANT_NO_CORUNNER check (it skips
# test_chase and the five mutants of chase.c and plat_win.c).
#
# Prints PASS/FAIL per check and "test.sh: N/N passed"; exit 1 on any
# failure. Takes a few minutes on Windows (mostly a1bench calibration).
set -uo pipefail
quick=0
if [ "${1:-}" = "--quick" ]; then quick=1; elif [ $# -gt 0 ]; then echo "usage: test.sh [--quick]" >&2; exit 2; fi
A1="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
B="$A1/build"
TMPD="$B/tmp"
pass=0
total=0
ok() { total=$((total + 1)); pass=$((pass + 1)); echo "PASS $1"; }
no() { total=$((total + 1)); echo "FAIL $1"; }
expect() { # expect NAME CONDITION-EXIT-STATUS
  if [ "$2" -eq 0 ]; then ok "$1"; else no "$1"; fi
}
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) win=1; exe=.exe ;;
  *) win=0; exe= ;;
esac

if ! bash "$A1/scripts/build.sh" "$B" >/dev/null; then
  no "build"
  echo "test.sh: $pass/$total passed"
  exit 1
fi
ok "build with -Wall -Wextra -Werror"
rm -rf "$TMPD"
mkdir -p "$TMPD"

if [ "$quick" = 0 ]; then
  "$B/test_chase$exe" >"$TMPD/test_chase.out"
  rc=$? # save first: the $(...) below would overwrite $?
  expect "test_chase ($(tail -n 1 "$TMPD/test_chase.out"))" "$rc"
  grep '^FAIL' "$TMPD/test_chase.out"
fi

# fma_tp must keep 10 separate FMA chains in the code the compiler makes
# (B1-11: with equal starting values gcc merged them into one chain, and
# no timing alone shows it). Counts the distinct destination registers of
# the vfmadd instructions in fma_tp. Flags as in scripts/build.sh.
fma_chains() { # fma_chains EXTRA_CFLAG... -> distinct FMA accumulators in fma_tp
  local s="$TMPD/kernels_$#.s"
  "${CC:-gcc}" -std=c11 -O2 -mavx2 -mfma "$@" -S "$A1/src/kernels.c" -o "$s" || { echo 0; return; }
  awk '/^fma_tp:/ { f = 1; next } /^[A-Za-z_][A-Za-z0-9_]*:/ { f = 0 }
       f && /vfmadd[0-9]+pd/ { print $NF }' "$s" | sort -u | wc -l
}
chains=$(fma_chains)
[ "$chains" -ge 10 ]
expect "fma_tp keeps 10 independent FMA chains ($chains in the generated code)" $?
chains=$(fma_chains -DMUTANT_FMA_SAME_INIT)
[ "$chains" -lt 10 ]
expect "mutant MUTANT_FMA_SAME_INIT is caught ($chains chain(s))" $?

HEADER="exp,kernel,config,n,data_bytes,place,vcpu,ccpu,rep,warmup,pos,accesses,unit,ticks,tick_hz,ns,ns_per_access,min_time_ok,migrated,co_migrated,overlap_ok,co_accesses,co_rate_per_s,max_other_busy,busy_cpu,busy_flag,avail_mib,seed"

# check_csv FILE ROWS SIB OTHER: header, row count and per-row invariants.
check_csv() {
  awk -F, -v want="$HEADER" -v rows="$2" -v sib="$3" -v oth="$4" '
    NR == 1 { if ($0 != want) { print "  bad header"; bad = 1 }
              for (i = 1; i <= NF; i++) c[$i] = i; next }
    { n++
      if ($c["migrated"] != 0 || $c["co_migrated"] != 0) { print "  row " NR ": migrated"; bad = 1 }
      if ($c["overlap_ok"] != 1) { print "  row " NR ": no overlap"; bad = 1 }
      if ($c["min_time_ok"] != 1) { print "  row " NR ": rep under --min-ms"; bad = 1 }
      if ($c["warmup"] != ($c["rep"] == 0)) { print "  row " NR ": warmup flag"; bad = 1 }
      if (!($c["ns"] > 0) || !($c["ns_per_access"] > 0) || !($c["accesses"] > 0)) { print "  row " NR ": zero time"; bad = 1 }
      p = $c["place"]; cc = $c["ccpu"]
      if (p == "alone" && (cc != -1 || $c["co_accesses"] != 0)) { print "  row " NR ": alone has co-runner"; bad = 1 }
      if (p == "sibling" && cc != sib) { print "  row " NR ": sibling cpu " cc " != " sib; bad = 1 }
      if (p == "other" && cc != oth) { print "  row " NR ": other cpu " cc " != " oth; bad = 1 }
      if (p != "alone" && !($c["co_accesses"] > 0 && $c["co_rate_per_s"] > 0)) { print "  row " NR ": co-runner did no work"; bad = 1 }
      if ($c["busy_flag"] == 1) flagged++
    }
    END { if (n != rows) { print "  rows " n " != " rows; bad = 1 }
          if (flagged) print "  note: " flagged " rows busy-flagged (rule 9 data, not a failure)"
          exit bad }' "$1"
}

win_checks() { # win_checks BUILD_DIR -> runs the Windows checks against that build
  local d="$1" out sib oth rc
  # Where 2 MiB pages come from: the boot-time holder's pool if it runs
  # (scripts/install_lp_holder.ps1), else VirtualAlloc. Printed, not tested:
  # it is a fact about the machine.
  echo "note: large pages from: $("$d/a1bench.exe" maxalloc --max-mib 2 | sed -n '2s/^[^"]*"\([^"]*\)".*/\1/p')"
  local hs="${ProgramData:-C:/ProgramData}/A1LargePagePool/status.txt"
  [ -f "$hs" ] && echo "note: lp_holder status: $(cat "$hs")"
  "$d/test_win.exe" "$A1/data/raw/env.txt" >"$TMPD/test_win.out"
  rc=$? # save first: the $(...) below would overwrite $?
  expect "test_win ($(tail -n 1 "$TMPD/test_win.out"))" "$rc"
  grep '^FAIL' "$TMPD/test_win.out"
  # Code check only: how much Windows can supply is H8's measurement, not a
  # test. One verified 2 MiB page, as a single buffer and as a chunk.
  "$d/a1bench.exe" maxalloc --max-mib 2 >"$TMPD/maxalloc.csv" &&
    "$d/a1bench.exe" maxalloc --max-mib 2 --chunks >>"$TMPD/maxalloc.csv" &&
    grep -q '^single,2,PASS,' "$TMPD/maxalloc.csv" && grep -q '^chunks,2,PASS,' "$TMPD/maxalloc.csv"
  expect "maxalloc: one verified 2 MiB page, single and --chunks" $?

  out=$("$d/a1bench.exe" topo)
  expect "a1bench topo" $?
  sib=$(sed -n 's/^default vcpu 2 sibling \([0-9]*\) other \([0-9]*\)$/\1/p' <<<"$out")
  oth=$(sed -n 's/^default vcpu 2 sibling \([0-9]*\) other \([0-9]*\)$/\2/p' <<<"$out")
  [ -n "$sib" ] && [ -n "$oth" ]
  expect "a1bench topo names sibling ($sib) and other ($oth) of CPU 2" $?

  "$d/lp_holder.exe" >/dev/null 2>&1
  rc=$?
  [ "$rc" -eq 2 ]
  expect "lp_holder: no arguments exit 2 (got $rc)" $?
  "$d/lp_holder.exe" --mib 65536 --name 'Local\A1TestPool' --status "$TMPD/holder.txt" 2>/dev/null
  rc=$?
  [ "$rc" -eq 1 ] && grep -q '^FAIL Local\\A1TestPool CreateFileMapping 65536 MiB' "$TMPD/holder.txt"
  expect "lp_holder: impossible 64 GiB pool exits 1 and writes a FAIL status (got $rc)" $?

  local bad_args=(
    ""
    "run --exp x --kernel nope --places alone --out $TMPD/x.csv"
    "run --exp x --kernel chase --configs 4k:page --n 8 --bytes 64K --places alone --out $TMPD/x.csv"
    "run --exp x --kernel chase --configs 4k:page --bytes 64K --places alone --out $TMPD/x.csv"
    "run --exp x --kernel chase --configs 4k:page --n 8 --vcpu 0 --places alone --out $TMPD/x.csv"
    "run --exp x --kernel chase --configs 4k:page,4k:page --n 8 --places alone --out $TMPD/x.csv"
    "run --exp x --kernel fma_tp --places alone,alone --out $TMPD/x.csv"
    "run --exp x --kernel stream --configs 4k:page --bytes 1M --places alone --out $TMPD/x.csv"
    "run --exp x --kernel fma_tp --n 5 --places alone --out $TMPD/x.csv"
  )
  local a rc
  for a in "${bad_args[@]}"; do
    # shellcheck disable=SC2086 # word splitting of the argument string is intended
    "$d/a1bench.exe" $a 2>/dev/null
    rc=$?
    [ "$rc" -eq 2 ] && [ ! -e "$TMPD/x.csv" ]
    expect "bad arguments exit 2, write nothing: '${a:-<none>}' (got $rc)" $?
  done

  local csv="$TMPD/smoke.csv"
  "$d/a1bench.exe" run --exp smoke_fma --kernel fma_tp --places alone,sibling,other \
    --reps 2 --min-ms 20 --seed 5 --out "$csv" 2>/dev/null
  expect "run fma_tp alone,sibling,other" $?
  check_csv "$csv" 9 "$sib" "$oth"
  expect "CSV invariants: fma_tp group (9 rows)" $?

  # sweep: two groups in one process sharing one large-page pool
  printf '%s\n' '# smoke plan' \
    '--exp smoke_e2a --kernel chase --configs 4k:page,2m:packed --n 64 --places alone,sibling' \
    '--exp smoke_stream --kernel stream --configs 4k,2m --bytes 1M --places alone,other  # 2 groups' \
    >"$TMPD/plan.txt"
  "$d/a1bench.exe" sweep --plan "$TMPD/plan.txt" --reps 2 --min-ms 20 --seed 5 --out "$csv" \
    2>"$TMPD/sweep.err"
  expect "sweep: 2 groups appended to the same CSV" $?
  check_csv "$csv" 33 "$sib" "$oth"
  expect "CSV invariants after the sweep: one header, 9 + 12 + 12 rows" $?
  grep -q '^a1bench: pool 4 MiB of verified 2 MiB pages' "$TMPD/sweep.err"
  expect "sweep: one 4 MiB pool (largest group: 2 x 2 MiB, victim + co-runner)" $?

  local bad_plans=(
    "--exp a --kernel fma_tp --places alone --out x.csv"
    "--exp a --kernel fma_tp --places alone|--exp a --kernel fma_lat --places alone"
    "# only a comment"
  )
  local pl
  for pl in "${bad_plans[@]}"; do
    tr '|' '\n' <<<"$pl" >"$TMPD/badplan.txt"
    "$d/a1bench.exe" sweep --plan "$TMPD/badplan.txt" --reps 1 --min-ms 20 --out "$TMPD/x.csv" 2>/dev/null
    rc=$?
    [ "$rc" -eq 2 ] && [ ! -e "$TMPD/x.csv" ]
    expect "bad plan exits 2, writes nothing: '$pl' (got $rc)" $?
  done

  "$d/a1bench.exe" run --exp smoke_fma --kernel fma_tp --places alone,sibling,other \
    --reps 2 --min-ms 20 --seed 5 --out "$TMPD/seed.csv" 2>/dev/null
  # columns 1-11 (exp .. pos) only: column 12 on is measured, so it differs
  cmp -s <(sed -n '2,10p' "$csv" | cut -d, -f1-11) <(sed -n '2,10p' "$TMPD/seed.csv" | cut -d, -f1-11)
  expect "same seed gives the same shuffled order (rule 3)" $?

  printf 'some,other,header\n' >"$TMPD/other.csv"
  "$d/a1bench.exe" run --exp x --kernel fma_lat --places alone --reps 1 --min-ms 20 \
    --out "$TMPD/other.csv" 2>/dev/null
  rc=$?
  [ "$rc" -eq 1 ] && [ "$(cat "$TMPD/other.csv")" = "some,other,header" ]
  expect "refuses to append to a CSV with another header (got $rc)" $?

  "$d/a1bench.exe" run --exp x --kernel chase --configs 2m:page --n 100000 --places alone \
    --out "$TMPD/fail.csv" 2>"$TMPD/fail.err"
  rc=$?
  [ "$rc" -eq 1 ] && [ ! -e "$TMPD/fail.csv" ] && grep -q ALLOC_FAILED "$TMPD/fail.err"
  expect "impossible 2 MiB-page allocation: exit 1, ALLOC_FAILED, no CSV (got $rc)" $?

}

if [ "$win" = 1 ]; then
  win_checks "$B"
else
  echo "SKIP Windows checks (not on Windows)"
fi

# Mutants: each must make the named test fail.
mutant() { # mutant NAME TEST-COMMAND...
  local m="$1" d="$B/mutant_$1"
  shift
  if ! bash "$A1/scripts/build.sh" "$d" "-D$m" >/dev/null; then
    no "mutant $m builds"
    return
  fi
  if "$@" "$d" >"$TMPD/$m.out" 2>&1; then
    no "mutant $m is caught (its test still passed)"
  else
    ok "mutant $m is caught"
  fi
}
run_chase() { "$1/test_chase$exe"; }
run_win() { "$1/test_win.exe" "$A1/data/raw/env.txt"; }
run_corunner() {
  "$1/a1bench.exe" run --exp m --kernel fma_tp --places alone,sibling --reps 1 --min-ms 20 \
    --out "$TMPD/mutant_corunner.csv" &&
    check_csv "$TMPD/mutant_corunner.csv" 4 "$(sed -n 's/^default vcpu 2 sibling \([0-9]*\).*/\1/p' <<<"$("$1/a1bench.exe" topo)")" -1
}
if [ "$quick" = 0 ]; then
  mutant MUTANT_POW2_STRIDE run_chase
  mutant MUTANT_TWO_CYCLE run_chase
fi
if [ "$win" = 1 ]; then
  if [ "$quick" = 0 ]; then
    mutant MUTANT_WRONG_SIBLING run_win
    mutant MUTANT_NO_AFFINITY run_win
    mutant MUTANT_FALLBACK run_win
  fi
  mutant MUTANT_NO_CORUNNER run_corunner
fi

echo "test.sh: $pass/$total passed"
[ "$pass" -eq "$total" ]
