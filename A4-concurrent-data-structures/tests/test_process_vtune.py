#!/usr/bin/env python3
"""test_process_vtune.py RAW_DIR PROCESSED_DIR - checks scripts/process_vtune.py.

1. Processing RAW_DIR into a temporary folder is byte-identical to the
   committed e7_counters.csv and e7_verdicts.csv.
2. Every output CSV parses with one column count.
3. An independent recompute (written here, not imported) of
   xsnp_fwd per op, clk per op and clk/ref for every configuration
   agrees with e7_counters.csv to 6 significant digits.
4. Negative control: changing one raw count changes the output.
stdlib only."""
import csv
import filecmp
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "scripts", "process_vtune.py")
res = []


def check(ok, name):
    res.append(ok)
    print(("PASS " if ok else "FAIL ") + name)


def run(raw, out):
    return subprocess.run([sys.executable, SCRIPT, raw, out], capture_output=True, text=True).returncode == 0


raw, proc = sys.argv[1], sys.argv[2]
names = ("e7_counters.csv", "e7_verdicts.csv")
with tempfile.TemporaryDirectory() as td:
    ok = run(raw, td)
    check(ok and all(filecmp.cmp(os.path.join(td, n), os.path.join(proc, n), shallow=False) for n in names),
          "reprocessing the raw VTune folder reproduces the committed E7 CSVs byte for byte")

ok = True
for n in names:
    with open(os.path.join(proc, n), newline="") as f:
        rows = list(csv.reader(f))
    ok &= len(rows) > 1 and len({len(r) for r in rows}) == 1
check(ok, "E7 CSVs parse with one column count")


def ev(path, name):
    with open(path, newline="") as f:
        r = next(csv.DictReader(f))
    return int(r["Hardware Event Count:" + name])


def ops(path):
    tot = 0
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            tot += int(r["ops"]) * (int(r["threads"]) if r["mode"] == "counter" else 1)
    return tot


with open(os.path.join(proc, "e7_counters.csv"), newline="") as f:
    committed = {r["config"]: r for r in csv.DictReader(f)}
bad = 0
for cfg, r in committed.items():
    b = os.path.join(raw, cfg)
    d = ops(b + "_r6.csv") - ops(b + "_r2.csv")
    fwd = (ev(b + "_r6.events.csv", "MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD")
           - ev(b + "_r2.events.csv", "MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD")) / d
    clk6, clk2 = ev(b + "_r6.events.csv", "CPU_CLK_UNHALTED.THREAD"), ev(b + "_r2.events.csv", "CPU_CLK_UNHALTED.THREAD")
    ref6, ref2 = ev(b + "_r6.events.csv", "CPU_CLK_UNHALTED.REF_TSC"), ev(b + "_r2.events.csv", "CPU_CLK_UNHALTED.REF_TSC")
    for mine, theirs in (("%.6g" % fwd, r["xsnp_fwd_per_op"]), ("%.6g" % ((clk6 - clk2) / d), r["clk_per_op"]),
                         ("%.4f" % ((clk6 - clk2) / (ref6 - ref2)), r["clk_over_ref"])):
        if mine != theirs:
            bad += 1
            print("  mismatch", cfg, mine, theirs)
check(bad == 0 and len(committed) == 9, "independent recompute of 27 values agrees (%d mismatches)" % bad)

with tempfile.TemporaryDirectory() as td:
    r2 = os.path.join(td, "raw")
    shutil.copytree(raw, r2)
    p = os.path.join(r2, "H10_atomic_8B_2c_r6.events.csv")
    with open(p, newline="") as f:
        rows = list(csv.reader(f))
    k = rows[0].index("Hardware Event Count:MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD")
    rows[1][k] = str(int(rows[1][k]) + 10007 * 1000)
    with open(p, "w", newline="") as f:
        csv.writer(f, lineterminator="\n").writerows(rows)
    out = os.path.join(td, "out")
    ok = run(r2, out) and not filecmp.cmp(os.path.join(out, "e7_counters.csv"),
                                          os.path.join(proc, "e7_counters.csv"), shallow=False)
    check(ok, "negative control: a changed raw count changes the output")

print("%d/%d passed" % (sum(res), len(res)))
sys.exit(0 if all(res) else 1)
