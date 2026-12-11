#!/usr/bin/env python3
"""test_process.py [RAW_DIR PROCESSED_DIR] - checks scripts/process.py.

Always: the R6 crossover interpolation, the R1/R7 medians and the G2-1
rerun replacement on known inputs. With RAW_DIR and PROCESSED_DIR: processing RAW_DIR twice gives
byte-identical files, and they equal the committed PROCESSED_DIR (the
fresh-clone reproduction check). stdlib only."""
import filecmp
import math
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
import process as pr  # noqa: E402

res = []


def check(ok, name):
    res.append(ok)
    print(("PASS " if ok else "FAIL ") + name)


# R6: ratio 0.5 at 10%, 2 at 20% -> log-linear midpoint sqrt(0.1 * 0.2)
rows = [(0.05, 100, 25, "k"), (0.1, 100, 50, "k"), (0.2, 100, 200, "k"), (0.5, 100, 500, "k")]
d, lo, hi, n = pr.crossover(rows)
check(abs(d - math.sqrt(0.02)) < 1e-12 and (lo, hi, n) == (0.1, 0.2, 1),
      f"R6 interpolation: d* = {d:.6g} in [{lo}, {hi}], 1 crossing")
d, lo, hi, n = pr.crossover([(0.1, 100, 10, "k"), (0.2, 100, 20, "k")])
check(d is None and n == 0, "R6: no crossing -> no d*")
_, _, _, n = pr.crossover([(0.1, 1, 0.5, "k"), (0.2, 1, 2, "k"), (0.3, 1, 0.5, "k")])
check(n == 2, "R6: two crossings are counted (first one reported)")

p = pr.Point(("x",))
p.ns = [(10, False), (12, True), (11, False), (100, True), (9, False)]
check(p.med() == 11 and p.med(True) == 10, "R1 median of all repetitions; R7 median of unflagged only")
p.ns = [(10, False), (12, True), (11, True)]
check(p.med(True) is None, "R7: fewer than 3 unflagged repetitions -> no unflagged median")

# gate G2-1: rerun points replace exactly the all-flagged points
def r(stage, d, ns, fl):
    return dict(exp="E3", kernel="gemm_simd", threads="4", m="8", k="8", n="8", density=d, structure="uniform",
                tile="-", ns_per_call=str(ns), busy_flag="1" if fl else "0", migrated="0", max_err_ratio="0.1",
                stage=stage)


rows = [r("main", "0.1", 100, True), r("main", "0.1", 110, True),      # load-hit
        r("main", "0.2", 100, True), r("main", "0.2", 101, False),     # partly flagged: kept
        r("rerun", "0.1", 80, False), r("rerun", "0.1", 90, True)]
out, g2 = pr.apply_rerun(rows)
ok = [(x["stage"], x["density"]) for x in out] == [("main", "0.2"), ("main", "0.2"), ("rerun", "0.1"), ("rerun", "0.1")]
ok &= len(g2) == 1 and g2[0][9:] == [2, 105, 2, 85, 1, 85 / 105]
check(ok, "G2-1: the rerun replaces the all-flagged point only, whatever its result")
check(pr.apply_rerun(rows[:4]) == (rows[:4], None), "G2-1: no rerun.csv, rows unchanged")
try:
    pr.apply_rerun(rows[2:])
    check(False, "G2-1: a rerun of a point that was not load-hit is refused")
except SystemExit:
    check(True, "G2-1: a rerun of a point that was not load-hit is refused")

if len(sys.argv) == 3:
    raw, committed = sys.argv[1], sys.argv[2]
    a, b = tempfile.mkdtemp(), tempfile.mkdtemp()
    script = os.path.join(HERE, "..", "scripts", "process.py")
    for o in (a, b):
        subprocess.run([sys.executable, script, raw, o], check=True)
    names = sorted(os.listdir(a))
    same = filecmp.cmpfiles(a, b, names, shallow=False)[0] == names
    check(same, f"processing twice is byte-identical ({len(names)} files)")
    cm = sorted(f for f in os.listdir(committed) if not f.startswith("."))
    match = cm == names and filecmp.cmpfiles(a, committed, names, shallow=False)[0] == names
    check(match, f"reprocessing the raw data reproduces the committed {committed}")

# reports/RESULTS_TABLES.md must be the current rendering of data/processed/
rt = subprocess.run([sys.executable, os.path.join(HERE, "..", "..", "tools", "results_tables.py"),
                     os.path.join(HERE, ".."), "--check"], capture_output=True, text=True)
check(rt.returncode == 0, "reports/RESULTS_TABLES.md matches data/processed/ (tools/results_tables.py --check)")

print(f"test_process: {sum(res)}/{len(res)} passed")
sys.exit(0 if all(res) else 1)
