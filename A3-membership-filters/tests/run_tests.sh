#!/usr/bin/env bash
# run_tests.sh - every A3 Batch 1 check, then the mutation check.
#   1. build with -Wall -Wextra -Werror
#   2. test_a3: key sets, no false negatives, FPR vs model for every filter,
#      bits per entry, XOR edge cases, cuckoo fill/full/delete, the delete
#      hazard
#   3. a3bench: argument errors, CSV invariants and the spread rule,
#      append, the false-negative stop (exit 3, no timed rows), estimate
#   4. mutants: each deliberate bug must make test_a3 fail
# Prints PASS/FAIL per check and "run_tests: N/N passed"; exit 1 on failure.
set -uo pipefail
A3="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
B="$A3/build"
T="$B/tmp"
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null 2>&1 || PY=python3
pass=0
total=0
ok() { total=$((total + 1)); pass=$((pass + 1)); echo "PASS $1"; }
no() { total=$((total + 1)); echo "FAIL $1"; }
expect() { if [ "$2" -eq 0 ]; then ok "$1"; else no "$1"; fi; }
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) exe=.exe ;; *) exe= ;; esac

if ! bash "$A3/scripts/build.sh" "$B" >/dev/null; then no "build"; echo "run_tests: $pass/$total passed"; exit 1; fi
ok "build with -Wall -Wextra -Werror"
rm -rf "$T"; mkdir -p "$T"
"$B/test_a3$exe" >"$T/test_a3.out"
rc=$?
expect "test_a3 ($(tail -n 1 "$T/test_a3.out"))" "$rc"
grep '^FAIL' "$T/test_a3.out"

A="$B/a3bench$exe"
HEADER="exp,op,filter,param,n,neg_share,threads,cpus,load_lo,load_hi,rep,pos,calls,ops,ns,ns_per_op,mops,bytes,bits_per_entry,false_pos,negatives,fpr,p50_ns,p95_ns,p99_ns,timer_p50_ns,timer_p99_ns,kicks,failures,retries,migrated,max_other_busy,busy_cpu,busy_flag,avail_mib,seed"
bad=0
for args in "point" "point 'x lookup bloom 0.01 1000 0 1'" "point 'x lookup nofilter 8 1000 0 1' --out $T/e.csv" \
            "point 'x lookup xor 12 1000 0 1' --out $T/e.csv" "point 'x lookup cuckoo 10 1000 0 1' --out $T/e.csv" \
            "point 'x lookup bloom 0.7 1000 0 1' --out $T/e.csv" "point 'x latency bloom 0.01 1000 0 2' --out $T/e.csv" \
            "point 'x insdel bloom 0.01 1000 0 1' --out $T/e.csv" "point 'x lookup bloom 0.01 1000 1.5 1' --out $T/e.csv" \
            "point 'x lookup bloom 0.01 0 0 1' --out $T/e.csv" "point 'x lookup bloom 0.01 1000 0 999' --out $T/e.csv" \
            "sweep --plan $T/none.plan --out $T/e.csv"; do
  eval "\"$A\" $args" >/dev/null 2>&1
  rc=$?
  [ "$rc" = 2 ] || { echo "  exit $rc for: $args"; bad=1; }
done
[ ! -s "$T/e.csv" ] || bad=1
expect "a3bench: 12 argument errors exit 2 and write no rows" $bad

csvck() { # csvck FILE REPS: header once, invariants, spread rule per timed point
  "$PY" - "$1" "$2" "$HEADER" <<'PYEOF'
import csv, statistics, sys
path, reps, header = sys.argv[1], int(sys.argv[2]), sys.argv[3]
lines = open(path, newline="").read().splitlines()
bad = []
if lines[0] != header: bad.append("bad header")
if header in lines[1:]: bad.append("header repeated")
runs = {}
for i, r in enumerate(csv.DictReader(lines)):
    if None in r or len(r) != len(header.split(",")): bad.append(f"row {i}: fields")
    if int(r["migrated"]) != 0: bad.append(f"row {i}: migrated")
    if int(float(r["failures"])) != 0: bad.append(f"row {i}: failures")
    if r["op"] == "space":
        if not (0 <= float(r["fpr"]) < 0.2 and float(r["bits_per_entry"]) > 0): bad.append(f"row {i}: space")
        continue
    if float(r["ns"]) <= 0 or float(r["ops"]) <= 0: bad.append(f"row {i}: timing")
    if r["op"] == "latency" and not (0 <= float(r["p50_ns"]) <= float(r["p95_ns"]) <= float(r["p99_ns"])): bad.append(f"row {i}: percentiles")
    if r["op"] in ("insert", "delete"): continue
    key = tuple(r[k] for k in ("exp", "op", "filter", "param", "n", "neg_share", "threads"))
    runs.setdefault(key, []).append((int(r["rep"]), float(r["ns_per_op"])))
for key, v in runs.items():
    first = [t for rep, t in v if rep < reps]
    extra = [t for rep, t in v if rep >= reps]
    if len(first) != reps: bad.append(f"{key}: {len(first)} reps")
    s = (max(first) - min(first)) / statistics.median(first)
    if len(extra) != (reps if s > 0.10 else 0): bad.append(f"{key}: spread {s:.3f}, {len(extra)} extra")
for b in bad[:5]: print("  " + b)
sys.exit(1 if bad else 0)
PYEOF
}
printf '%s\n' "a space bloom 0.01 20000 0 1" "a lookup bloom 0.01 20000 0.5 2" "a latency bloom 0.01 20000 0.9 1" \
  "a build bloom 0.01 20000 0 1" "b lookup xor 8 20000 0 1" "c lookup cuckoo 12 20000 0.9 1" \
  "d insdel cuckoo 8 4096 0 1" >"$T/s.plan"
"$A" sweep --plan "$T/s.plan" --out "$T/s.csv" --reps 3 --min-ms 5 2>/dev/null && csvck "$T/s.csv" 3 \
  && [ "$(grep -c ',insert,' "$T/s.csv")" = 57 ] && [ "$(grep -c ',delete,' "$T/s.csv")" = 57 ]
expect "a3bench sweep: every op, invariants, spread rule, 19 insert and 19 delete bands per repetition" $?
n1=$(wc -l <"$T/s.csv")
"$A" point "b lookup xor 8 20000 0 1" --out "$T/s.csv" --reps 3 --min-ms 5 2>/dev/null
added=$(($(wc -l <"$T/s.csv") - n1))
{ head -n 1 "$T/s.csv"; tail -n "$added" "$T/s.csv"; } >"$T/s_added.csv"
[ "$(grep -c '^exp,' "$T/s.csv")" = 1 ] && csvck "$T/s_added.csv" 3
expect "a3bench appends one complete block under the one header ($added rows)" $?
"$A" estimate --plan "$T/s.plan" | grep -q '^total 7 points'
expect "a3bench estimate reads the plan" $?
bash "$A3/scripts/build.sh" "$B/mut_alt" -DMUTANT_CUCKOO_ALT >/dev/null
"$B/mut_alt/a3bench$exe" point "x lookup cuckoo 8 200000 0 1" --out "$T/v.csv" --reps 2 --min-ms 5 2>"$T/v.err"
rc=$?
[ "$rc" = 3 ] && [ "$(wc -l <"$T/v.csv")" = 1 ] && grep -q "FALSE NEGATIVES" "$T/v.err"
expect "a filter with false negatives (MUTANT_CUCKOO_ALT) stops a3bench before timing: exit $rc, no row" $?
"$PY" "$A3/scripts/make_plans.py" "$T/full.plan" && "$A" estimate --plan "$T/full.plan" | grep -q '^total 163 points'
expect "make_plans.py writes the 163-point plan and a3bench accepts every line" $?
# B3-6: the Bloom parameter search (~0.2 s) is outside the timed build:
# ns per key at 20,000 keys is within 3x of that at 400,000 keys; the
# mutant that times the search must fail the same check
bcheck() { # bcheck A3BENCH -> 0 if per-key build cost is size-independent
  "$1" point "x build bloom 0.001 20000 0 1" --out "$T/b1.csv" --reps 3 --min-ms 5 2>/dev/null &&
    "$1" point "x build bloom 0.001 400000 0 1" --out "$T/b2.csv" --reps 3 --min-ms 5 2>/dev/null &&
    "$PY" - "$T/b1.csv" "$T/b2.csv" <<'PYEOF'
import csv, statistics, sys
a, b = (statistics.median(float(r["ns_per_op"]) for r in csv.DictReader(open(p))) for p in sys.argv[1:3])
sys.exit(0 if a < 3 * b else 1)
PYEOF
}
rm -f "$T/b1.csv" "$T/b2.csv"
bcheck "$A"
expect "Bloom build time excludes the parameter search (per key at 20k within 3x of 400k)" $?
bash "$A3/scripts/build.sh" "$B/mut_bpt" -DMUTANT_BUILD_PARAMS_TIMED >/dev/null
rm -f "$T/b1.csv" "$T/b2.csv"
! bcheck "$B/mut_bpt/a3bench$exe"
expect "mutant MUTANT_BUILD_PARAMS_TIMED fails that check" $?
# B3-4: every planned size puts cuckoo at 95% load (one more key would double the table)
okl=0
for n in $(awk '$2 == "space" && $3 == "cuckoo" && $4 == "8" { print $5 }' "$T/full.plan"); do
  "$A" point "E2 space cuckoo 8 $n 0 1" --out "$T/l$n.csv" --reps 1 2>/dev/null &&
    awk -F, 'NR == 2 { exit !($9 >= 0.949 && $9 <= 0.95 && $19 < 8.43) }' "$T/l$n.csv" || okl=1
done
[ -n "$n" ] && [ "$okl" = 0 ]
expect "cuckoo load is 95% (and 8-bit BPE < 8.43) at every planned size" $?
"$PY" "$A3/tests/test_process.py" >"$T/pr.out"
rc=$?
expect "test_process.py ($(tail -n 1 "$T/pr.out"))" "$rc"
grep '^FAIL' "$T/pr.out"
"$PY" "$A3/tests/test_make_plans.py" >"$T/mp.out"
rc=$?
expect "test_make_plans.py ($(tail -n 1 "$T/mp.out"))" "$rc"
grep '^FAIL' "$T/mp.out"

for m in BLOOM_ONE_BIT XOR_ASSIGN CUCKOO_ALT FP_LOST_BIT; do
  d="$B/mut_$m"
  if ! bash "$A3/scripts/build.sh" "$d" "-DMUTANT_$m" >/dev/null; then no "mutant $m builds"; continue; fi
  "$d/test_a3$exe" >"$T/mut_$m.out"
  rc=$?
  nf=$(grep -c '^FAIL' "$T/mut_$m.out")
  [ "$rc" != 0 ] && [ "$nf" -ge 1 ]
  st=$?   # captured first: a $(...) in expect's message would overwrite $?
  expect "mutant MUTANT_$m is caught (exit $rc, $nf failing checks)" $st
done
echo "run_tests: $pass/$total passed"
[ "$pass" = "$total" ]
