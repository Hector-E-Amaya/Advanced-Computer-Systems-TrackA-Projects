#!/usr/bin/env bash
# run_tests.sh [--quick] - every A4 check, then the mutation check.
#   1. build with -Wall -Wextra -Werror
#   2. test_a4: configurations, stripe layout, lock coverage, sequential
#      reference, clear/move, overlapping and disjoint stress at 2/4/8
#      threads for every strategy, size() during writes
#   3. a4bench: argument errors (exit 2, no rows), CSV invariants of a
#      small sweep (every repetition passed the correctness gate, hit rate
#      about 50%, size stays near N, inserts all land, counters land),
#      the spread rule, append and header checks, estimate
#   4. the runner's own gate: an a4bench built with a lost-update bug
#      in the shared count must stop with exit 3 before writing the row
#   5. make_plans.py: the sweep plan and the R4 rerun plan
#   6. mutants: each deliberate bug must make test_a4 fail with a failing
#      check (exit 1 and a FAIL line); a hang cut by the timeout, or a
#      crash, does not count as caught
#   7. Linux only: ThreadSanitizer and Helgrind over the stress tests
#      (clean), and the two data-race mutants must be reported by each
# --quick skips 6 and 7. Prints PASS/FAIL per check and
# "run_tests: N/N passed"; exit 1 on any failure.
set -uo pipefail
A4="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
B="$A4/build"
T="$B/tmp"
PY="${PYTHON:-python}"
command -v "$PY" >/dev/null 2>&1 || PY=python3
quick=0
[ "${1:-}" = "--quick" ] && quick=1
pass=0
total=0
ok() { total=$((total + 1)); pass=$((pass + 1)); echo "PASS $1"; }
no() { total=$((total + 1)); echo "FAIL $1"; }
expect() { if [ "$2" -eq 0 ]; then ok "$1"; else no "$1"; fi; }
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) exe=.exe; linux=0 ;; *) exe=; linux=1 ;; esac

if ! bash "$A4/scripts/build.sh" "$B" >/dev/null; then no "build"; echo "run_tests: $pass/$total passed"; exit 1; fi
ok "build with -Wall -Wextra -Werror"
rm -rf "$T"; mkdir -p "$T"
"$B/test_a4$exe" >"$T/test_a4.out"
rc=$?
expect "test_a4 ($(tail -n 1 "$T/test_a4.out"))" "$rc"
grep '^FAIL\|  FAIL' "$T/test_a4.out"

A="$B/a4bench$exe"
HEADER="exp,mode,workload,strategy,stripes,stride,n,threads,place,cpus,rep,pos,rounds,ops,ns,ns_per_op,mops,thread_imbalance,hit_rate,ins_ok,era_ok,size_after,refills,p50_ns,p95_ns,p99_ns,timer_p50_ns,timer_p99_ns,migrated,max_other_busy,busy_cpu,busy_flag,avail_mib,seed"
bad=0
for args in "point" "point 'x tput lookup coarse 1 1000 1 spread'" \
            "point 'x tput lookup coarse 2 1000 1 spread' --out $T/e.csv" \
            "point 'x tput lookup striped 1 1000 1 spread' --out $T/e.csv" \
            "point 'x tput lookup striped 1000 1000 1 spread' --out $T/e.csv" \
            "point 'x tput nothing coarse 1 1000 1 spread' --out $T/e.csv" \
            "point 'x lat insert striped 64 1000 1 spread' --out $T/e.csv" \
            "point 'x tput lookup coarse 1 1000 9 spread' --out $T/e.csv" \
            "point 'x tput lookup coarse 1 1000 1 middle' --out $T/e.csv" \
            "point 'x counter 32 atomic - - 2 spread' --out $T/e.csv" \
            "point 'x counter 64 fast - - 2 spread' --out $T/e.csv" \
            "point 'x tput lookup coarse 1 10 1 spread' --out $T/e.csv" \
            "sweep --plan $T/none.plan --out $T/e.csv"; do
  eval "\"$A\" $args" >/dev/null 2>&1
  rc=$?
  [ "$rc" = 2 ] || { echo "  exit $rc for: $args"; bad=1; }
done
[ ! -s "$T/e.csv" ] || bad=1
expect "a4bench: 13 argument errors exit 2 and write no rows" $bad

cat >"$T/s.plan" <<'EOF'
# small sweep for the CSV checks
S tput lookup coarse 1 10000 1 spread
S tput lookup striped 1024 10000 2 spread
S tput insert striped 64 20000 2 spread
S tput update striped_unpad 16 10000 2 spread
S tput mixed coarse_rw 1 10000 2 spread
S tput update striped_gsize 1024 10000 2 spread
S lat mixed striped 1024 10000 2 spread
S counter 64 atomic - - 2 spread
S counter 8 plain - - 1 spread
EOF
"$A" sweep --plan "$T/s.plan" --out "$T/s.csv" --reps 2 --min-ms 5 --seed 11 2>"$T/s.err"
expect "a4bench: small sweep runs (exit 0)" $?
"$PY" - "$T/s.csv" "$HEADER" <<'PYEOF'
import csv, statistics, sys
path, header = sys.argv[1], sys.argv[2]
lines = open(path, newline="").read().splitlines()
bad = []
if lines[0] != header: bad.append("bad header")
rows = list(csv.DictReader(lines))
pts = {}
for i, r in enumerate(rows):
    if None in r or len(r) != len(header.split(",")): bad.append(f"row {i}: fields")
    if r["migrated"] != "0": bad.append(f"row {i}: migrated")
    if r["busy_flag"] != str(int(float(r["max_other_busy"]) > 0.10)): bad.append(f"row {i}: busy flag")
    k = (r["mode"], r["workload"], r["strategy"], r["stripes"], r["n"], r["threads"], r["place"])
    pts.setdefault(k, []).append(r)
    if r["mode"] == "counter":
        if float(r["ns_per_op"]) <= 0: bad.append(f"row {i}: counter time")
        continue
    n = int(r["n"])
    if r["workload"] == "insert":
        if int(r["ins_ok"]) != n * int(r["rounds"]) or int(r["size_after"]) != n: bad.append(f"row {i}: insert count")
    else:
        if abs(int(r["size_after"]) - n) > 0.05 * n: bad.append(f"row {i}: size drifted {r['size_after']}")
        if r["workload"] in ("lookup", "mixed") and abs(float(r["hit_rate"]) - 0.5) > 0.05: bad.append(f"row {i}: hit rate {r['hit_rate']}")
        if r["workload"] == "lookup" and (r["ins_ok"] != "0" or r["era_ok"] != "0"): bad.append(f"row {i}: lookup wrote")
    if r["mode"] == "lat":
        if not (0 < float(r["p50_ns"]) <= float(r["p95_ns"]) <= float(r["p99_ns"])): bad.append(f"row {i}: percentiles")
    if r["strategy"] == "striped_unpad" and r["stride"] != "0": bad.append(f"row {i}: stride")
for k, v in pts.items():
    t = [float(r["ns_per_op"]) for r in v]
    sp = (max(t[:2]) - min(t[:2])) / statistics.median(t[:2])
    want = 4 if (sp > 0.10 and k[0] != "lat") else 2
    if len(v) != want: bad.append(f"{k}: {len(v)} rows, spread rule wants {want}")
    if sorted({int(r['rep']) for r in v}) != list(range(want)): bad.append(f"{k}: rep numbers")
print("\n".join(bad[:10]))
sys.exit(1 if bad else 0)
PYEOF
expect "CSV: header, no migration, busy flag, gate fields, hit rate, size, spread rule" $?
"$A" point "S tput lookup coarse 1 10000 1 spread" --out "$T/s.csv" --reps 1 --min-ms 5 2>/dev/null
rc=$?
[ "$rc" = 0 ] && [ "$(grep -c '^exp,' "$T/s.csv")" = 1 ]
expect "append keeps one header" $?
echo "other,header" >"$T/h.csv"
"$A" point "S tput lookup coarse 1 10000 1 spread" --out "$T/h.csv" --reps 1 --min-ms 5 >/dev/null 2>&1
[ $? = 2 ] && [ "$(wc -l <"$T/h.csv")" = 1 ]
expect "a CSV with another header is refused" $?
"$A" estimate --plan "$T/s.plan" | grep -q "^total 9 points"
expect "estimate counts the plan" $?

# 4. the runner's correctness gate
bash "$A4/scripts/build.sh" "$B/gate" -DMUTANT_COUNT_PLAIN >/dev/null 2>&1
"$B/gate/a4bench$exe" point "G tput update striped_gsize 1024 10000 4 spread" --out "$T/g.csv" --reps 3 --min-ms 20 2>"$T/g.err"
rc=$?
[ "$rc" = 3 ] && [ "$(cat "$T/g.csv" 2>/dev/null | grep -c "^G,")" -lt 3 ] && grep -q "size" "$T/g.err"
expect "runner gate: lost updates in the shared count stop the run (exit $rc)" $?

# 5. plans
"$PY" "$A4/scripts/make_plans.py" "$T/full.plan" >/dev/null && [ "$(grep -vc '^#' "$T/full.plan")" = 188 ] &&
  "$A" estimate --plan "$T/full.plan" >/dev/null
expect "make_plans: 188 unique points that a4bench accepts" $?
"$PY" - "$T/s.csv" "$T/r.csv" <<'PYEOF'
import csv, sys
rows = list(csv.DictReader(open(sys.argv[1], newline="")))
w = csv.DictWriter(open(sys.argv[2], "w", newline=""), fieldnames=rows[0].keys())
w.writeheader()
for r in rows:
    r = dict(r)
    if r["strategy"] == "coarse_rw": r["busy_flag"] = "1"   # all reps flagged
    elif r["strategy"] == "coarse" and r["rep"] == "0": r["busy_flag"] = "1"  # only some
    else: r["busy_flag"] = "0"
    w.writerow(r)
PYEOF
"$PY" "$A4/scripts/make_plans.py" rerun "$T/r.csv" "$T/s.plan" "$T/rr.plan" >/dev/null &&
  [ "$(grep -v '^#' "$T/rr.plan")" = "S tput mixed coarse_rw 1 10000 2 spread" ]
expect "make_plans rerun: exactly the all-flagged point" $?
"$PY" "$A4/tests/test_process.py" >"$T/pr.out"
rc=$?
expect "test_process.py ($(tail -n 1 "$T/pr.out"))" "$rc"
grep '^FAIL' "$T/pr.out"

if [ "$quick" = 0 ]; then
  for m in STRIPE_BY_KEY FIND_UNLOCKED CHECK_THEN_ACT COUNT_PLAIN ERASE_NO_COUNT; do
    bash "$A4/scripts/build.sh" "$B/mut_$m" "-DMUTANT_$m" >/dev/null 2>&1 || { no "mutant $m builds"; continue; }
    # caught = a failing check (exit 1 with a FAIL line); a timeout or a
    # crash does not count. --stop-on-fail ends the run at the first FAIL.
    timeout 900 "$B/mut_$m/test_a4$exe" --stop-on-fail >"$T/mut_$m.out" 2>&1
    rc=$?
    nf=$(grep -c '^FAIL' "$T/mut_$m.out")
    first=$(grep -m 1 '^FAIL' "$T/mut_$m.out")
    [ "$rc" = 1 ] && [ "$nf" -ge 1 ]
    st=$?   # captured before any other command can overwrite $?
    expect "mutant $m caught (exit $rc: ${first:-no failing check}; last line: $(tail -n 1 "$T/mut_$m.out"))" $st
  done
  if [ "$linux" = 1 ]; then
    if bash "$A4/scripts/build.sh" "$B/tsan" -fsanitize=thread -O1 >/dev/null 2>&1; then
      # TSan's deadlock detector tracks at most 64 held locks, and ht_size
      # holds all 1024 stripe locks; it is turned off (lock order is
      # argued in ht.c and exercised by T8)
      TSAN_OPTIONS="detect_deadlocks=0 halt_on_error=0" "$B/tsan/test_a4" --quick >"$T/tsan.out" 2>&1
      rc=$?
      [ "$rc" = 0 ] && ! grep -q "WARNING: ThreadSanitizer" "$T/tsan.out"
      st=$?
      expect "ThreadSanitizer: stress tests clean ($(tail -n 1 "$T/tsan.out"))" $st
      for m in FIND_UNLOCKED STRIPE_BY_KEY; do
        bash "$A4/scripts/build.sh" "$B/tsan_$m" -fsanitize=thread -O1 "-DMUTANT_$m" >/dev/null 2>&1
        TSAN_OPTIONS="detect_deadlocks=0 halt_on_error=1" timeout 600 "$B/tsan_$m/test_a4" --quick >"$T/tsan_$m.out" 2>&1
        grep -q "WARNING: ThreadSanitizer: data race" "$T/tsan_$m.out"
        expect "ThreadSanitizer reports the data race in mutant $m" $?
      done
    else
      echo "SKIP ThreadSanitizer: this gcc cannot build with -fsanitize=thread"
    fi
    if command -v valgrind >/dev/null 2>&1; then
      # Helgrind runs the threads one at a time: smaller stress (--ops 2000),
      # fair scheduling (otherwise a spinning thread can starve a lock
      # holder), and no T8 (one ht_size holds 1024 locks, which takes
      # seconds per call under Helgrind's bookkeeping; TSan keeps T8)
      HG=(valgrind --tool=helgrind --fair-sched=yes)
      bash "$A4/scripts/build.sh" "$B/hg" -O1 >/dev/null 2>&1
      timeout 1200 "${HG[@]}" "$B/hg/test_a4" --ops 2000 --no-t8 >"$T/hg.out" 2>&1
      rc=$?
      [ "$rc" = 0 ] && grep -q "ERROR SUMMARY: 0 errors" "$T/hg.out"
      st=$?
      expect "Helgrind: stress tests clean ($(grep -m 1 'ERROR SUMMARY' "$T/hg.out" | sed 's/^==[0-9]*== //'))" $st
      for m in FIND_UNLOCKED STRIPE_BY_KEY; do
        bash "$A4/scripts/build.sh" "$B/hg_$m" -O1 "-DMUTANT_$m" >/dev/null 2>&1
        timeout 900 "${HG[@]}" "$B/hg_$m/test_a4" --ops 2000 --no-t8 --stop-on-fail >"$T/hg_$m.out" 2>&1
        grep -q "Possible data race" "$T/hg_$m.out"
        expect "Helgrind reports the data race in mutant $m" $?
      done
    else
      echo "SKIP Helgrind: valgrind not installed"
    fi
  else
    echo "SKIP ThreadSanitizer: not available for MinGW gcc on Windows (run on Linux)"
  fi
fi
echo "run_tests: $pass/$total passed"
[ "$pass" = "$total" ]
