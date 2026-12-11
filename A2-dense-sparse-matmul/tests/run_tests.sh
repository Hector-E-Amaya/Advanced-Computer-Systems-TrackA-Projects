#!/usr/bin/env bash
# run_tests.sh - every A2 Batch 1 check, then the mutation check.
#
#   1. build with -Wall -Wextra -Werror (scripts/build.sh)
#   2. test_a2: generator, conversion, the reference check, every kernel at
#      every thread count against the FP64 bound, bit-identical results
#      across thread counts, pool pinning, row splits, roofline probes
#   3. generated code (A2 concern 1, A1 bug B1-11): scalar.c has no packed
#      float arithmetic, and the same check finds some in a -O3 build
#      without the no-vectorize flags (negative control); the 6x16
#      micro-kernel and peak_fma keep >= 12 independent FMA accumulators
#   4. a2bench: argument errors, CSV header and invariants, append, seed
#      determinism, estimate, and a wrong kernel stops the run (exit 3, no
#      row)
#   5. test_make_plans.py: the stage rules R4 and R5 and the G2-1 rerun
#      plans; test_process.py: R1, R6, R7 and the G2-1 replacement
#   6. mutants: each deliberate bug is built and must make test_a2 fail
#
# Prints PASS/FAIL per check and "run_tests: N/N passed"; exit 1 on any
# failure.
set -uo pipefail
A2="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
B="$A2/build"
TMPD="$B/tmp"
CC="${CC:-gcc}"
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null 2>&1 || PY=python3
pass=0
total=0
ok() { total=$((total + 1)); pass=$((pass + 1)); echo "PASS $1"; }
no() { total=$((total + 1)); echo "FAIL $1"; }
expect() { if [ "$2" -eq 0 ]; then ok "$1"; else no "$1"; fi; }
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) exe=.exe ;;
  *) exe= ;;
esac

if ! bash "$A2/scripts/build.sh" "$B" >/dev/null; then
  no "build"
  echo "run_tests: $pass/$total passed"
  exit 1
fi
ok "build with -Wall -Wextra -Werror"
rm -rf "$TMPD"
mkdir -p "$TMPD"

"$B/test_a2$exe" >"$TMPD/test_a2.out"
rc=$?
expect "test_a2 ($(tail -n 1 "$TMPD/test_a2.out"))" "$rc"
grep '^FAIL' "$TMPD/test_a2.out"

# ---- generated code ----
PACKED='v(add|sub|mul|div|fmadd[0-9]+|fmsub[0-9]+|fnmadd[0-9]+)ps'
packed() { # packed FLAGS... -> packed float instructions in scalar.c
  "$CC" -std=c11 -mavx2 -mfma "$@" -S "$A2/src/scalar.c" -o "$TMPD/scalar.s" || { echo -1; return; }
  grep -cE "$PACKED" "$TMPD/scalar.s"
}
n=$(packed -O2 -fno-tree-vectorize -fno-tree-slp-vectorize)
[ "$n" = 0 ]
expect "scalar.c as built has no packed float arithmetic ($n instructions)" $?
n=$(packed -O3)
[ "$n" -gt 0 ]
expect "negative control: the same check finds $n packed instructions in scalar.c at -O3 without the flags" $?
"$CC" -std=c11 -O2 -mavx2 -mfma -S "$A2/src/simd.c" -o "$TMPD/simd.s"
accs() { # accs FUNCTION -> distinct destination registers of its packed FMAs
  awk -v fn="$1" '$0 ~ "^" fn ":" { f = 1; next } /^[A-Za-z_][A-Za-z0-9_.]*:/ { f = 0 }
       f && /vfmadd[0-9]+ps/ { print $NF }' "$TMPD/simd.s" | sort -u | wc -l
}
n=$(accs gemm_simd_kernel_6x16)
[ "$n" -ge 12 ]
expect "gemm_simd_kernel_6x16 keeps 12 FMA accumulators ($n)" $?
n=$(accs peak_fma)
[ "$n" -ge 12 ]
expect "peak_fma keeps 12 independent FMA chains ($n)" $?

# ---- a2bench ----
A="$B/a2bench$exe"
HEADER="exp,kernel,threads,cpus,m,k,n,density,structure,nnz,layout,tile,rep,pos,calls,ticks,tick_hz,ns,ns_per_call,flops_exec,flops_useful,bytes_probe,gflops,min_time_ok,migrated,max_other_busy,busy_cpu,busy_flag,max_err_ratio,avail_mib,seed"
bad=0
for args in "point" "point 'x gemm_simd 1 8 8 8 1 uniform'" "point 'x nokernel 1 8 8 8 1 uniform' --out $TMPD/e.csv" \
            "point 'x convert 2 8 8 8 1 uniform' --out $TMPD/e.csv" "point 'x gemm_naive 1 8 8 8 1.5 uniform' --out $TMPD/e.csv" \
            "point 'x spmm_scalar 1 8 8 8 0.5 diagonal' --out $TMPD/e.csv" "point 'x spmm_scalar 1 8 8 8 0.5 uniform 4:4:4' --out $TMPD/e.csv" \
            "sweep --plan $TMPD/none.plan --out $TMPD/e.csv" "point 'x gemm_naive 999 8 8 8 1 uniform' --out $TMPD/e.csv"; do
  eval "\"$A\" $args" >/dev/null 2>&1
  rc=$?
  [ "$rc" = 2 ] || { echo "  exit $rc for: $args"; bad=1; }
done
[ ! -s "$TMPD/e.csv" ] || bad=1
expect "a2bench: 9 argument errors exit 2 and write no rows" $bad

csvck() { # csvck FILE POINTS REPS: header once, per-row invariants, and the
  # spread rule: a point has REPS rows, or 2 x REPS when its first REPS
  # repetitions spread more than 10% ((max - min) / median of ns_per_call)
  "$PY" - "$1" "$2" "$3" "$HEADER" <<'PYEOF'
import csv, statistics, sys
path, points, reps, header = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
lines = open(path, newline="").read().splitlines()
bad = []
if lines[0] != header: bad.append("bad header")
if header in lines[1:]: bad.append("header repeated")
runs = {}
for i, r in enumerate(csv.DictReader(lines)):
    if len(r) != len(header.split(",")) or None in r: bad.append(f"row {i}: fields")
    if int(r["migrated"]) != 0: bad.append(f"row {i}: migrated")
    if not 0 <= float(r["max_err_ratio"]) <= 1: bad.append(f"row {i}: err")
    calls, ns, npc = int(r["calls"]), float(r["ns"]), float(r["ns_per_call"])
    if calls < 1 or ns <= 0 or abs(npc * calls - ns) > 0.01 * ns: bad.append(f"row {i}: timing")
    key = tuple(r[k] for k in ("exp", "kernel", "threads", "m", "k", "n", "density", "structure", "tile"))
    runs.setdefault(key, []).append((int(r["rep"]), npc))
if len(runs) != points: bad.append(f"{len(runs)} points, want {points}")
for key, v in runs.items():
    first = [t for rep, t in v if rep < reps]
    extra = [t for rep, t in v if rep >= reps]
    if len(first) != reps: bad.append(f"{key}: {len(first)} reps")
    spread = (max(first) - min(first)) / statistics.median(first)
    want = reps if spread > 0.10 else 0
    if len(extra) != want: bad.append(f"{key}: spread {spread:.3f}, {len(extra)} extra reps")
for b in bad[:5]: print("  " + b)
sys.exit(1 if bad else 0)
PYEOF
}
P1="t1 spmm_simd16 2 300 200 70 0.05 powerlaw"
"$A" point "$P1" --out "$TMPD/p.csv" --reps 3 --min-ms 5 --seed 7 2>/dev/null
rc=$?
[ "$rc" = 0 ] && csvck "$TMPD/p.csv" 1 3
expect "a2bench point: exit 0, header, 3 repetitions (+3 if spread > 10%), no migration, err/bound <= 1" $?
# append: the second run adds one complete block of 3 repetitions (6 under
# the spread rule, so the count is not fixed; T-1), under the one header
n1=$(wc -l <"$TMPD/p.csv")
"$A" point "$P1" --out "$TMPD/p.csv" --reps 3 --min-ms 5 --seed 7 2>/dev/null
added=$(($(wc -l <"$TMPD/p.csv") - n1))
{ head -n 1 "$TMPD/p.csv"; tail -n "$added" "$TMPD/p.csv"; } >"$TMPD/p_added.csv"
[ "$(grep -c '^exp,' "$TMPD/p.csv")" = 1 ] && csvck "$TMPD/p_added.csv" 1 3
expect "a2bench appends a second run under the one header ($added rows, a complete block)" $?
"$A" point "$P1" --out "$TMPD/q.csv" --reps 1 --min-ms 5 --seed 8 2>/dev/null
e7=$(awk -F, 'NR == 2 { print $29 }' "$TMPD/p.csv"); e7b=$(awk -F, 'NR == 5 { print $29 }' "$TMPD/p.csv")
e8=$(awk -F, 'NR == 2 { print $29 }' "$TMPD/q.csv")
[ -n "$e7" ] && [ "$e7" = "$e7b" ] && [ "$e7" != "$e8" ]
expect "same seed -> same input (err/bound $e7 = $e7b), another seed -> another ($e8)" $?
echo "x,y" >"$TMPD/h.csv"
"$A" point "$P1" --out "$TMPD/h.csv" --reps 1 --min-ms 5 >/dev/null 2>&1
rc=$?
[ "$rc" = 2 ] && [ "$(wc -l <"$TMPD/h.csv")" = 1 ]
expect "a2bench refuses to append to a CSV with another header (exit $rc)" $?
printf '%s\n' "# t" "a gemm_simd 1 64 64 64 1 uniform" "a spmm_scalar 1 64 64 64 0.1 uniform" \
  "b peak_fma 1 - - - - -" "c bw_read 1 1 - - - -" "d convert 1 64 64 64 0.1 uniform" >"$TMPD/s.plan"
"$A" sweep --plan "$TMPD/s.plan" --out "$TMPD/s.csv" --reps 2 --min-ms 5 2>/dev/null && csvck "$TMPD/s.csv" 5 2
expect "a2bench sweep: dense, sparse, probe and conversion points, the spread rule holds" $?
"$A" estimate --plan "$TMPD/s.plan" | grep -q '^total 5 points'
expect "a2bench estimate reads the plan (5 points)" $?
bash "$A2/scripts/build.sh" "$B/mut_rowptr" -DMUTANT_ROWPTR_OFF >/dev/null
"$B/mut_rowptr/a2bench$exe" point "$P1" --out "$TMPD/v.csv" --reps 2 --min-ms 5 2>"$TMPD/v.err"
rc=$?
[ "$rc" = 3 ] && [ "$(wc -l <"$TMPD/v.csv")" = 1 ] && grep -q "VALIDATION FAILED" "$TMPD/v.err"
expect "a wrong kernel (MUTANT_ROWPTR_OFF) stops a2bench before timing: exit $rc, no row" $?

"$PY" "$A2/tests/test_make_plans.py" >"$TMPD/mp.out"
rc=$?
expect "test_make_plans.py ($(tail -n 1 "$TMPD/mp.out"))" "$rc"
grep '^FAIL' "$TMPD/mp.out"
"$PY" "$A2/tests/test_process.py" >"$TMPD/pr.out"
rc=$?
expect "test_process.py ($(tail -n 1 "$TMPD/pr.out"))" "$rc"
grep '^FAIL' "$TMPD/pr.out"

# ---- mutants ----
for m in ROWPTR_OFF DROP_REMAINDER THREAD_GAP NO_AFFINITY; do
  d="$B/mut_$m"
  if ! bash "$A2/scripts/build.sh" "$d" "-DMUTANT_$m" >/dev/null; then no "mutant $m builds"; continue; fi
  "$d/test_a2$exe" >"$TMPD/mut_$m.out"
  rc=$?
  nf=$(grep -c '^FAIL' "$TMPD/mut_$m.out")
  [ "$rc" != 0 ] && [ "$nf" -ge 1 ]
  st=$?   # captured first: a $(...) in expect's message would overwrite $?
  expect "mutant MUTANT_$m is caught (exit $rc, $nf failing checks)" $st
done

echo "run_tests: $pass/$total passed"
[ "$pass" = "$total" ]
