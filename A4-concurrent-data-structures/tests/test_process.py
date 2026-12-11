#!/usr/bin/env python3
"""test_process.py [RAW_DIR PROCESSED_DIR] - checks scripts/process.py.

Always: Karp-Flatt (R5) on known speedups, the verdict outcome rule, and
the R4 rerun replacement, on known inputs. With RAW_DIR and
PROCESSED_DIR: processing RAW_DIR twice is byte-identical and equals the
committed PROCESSED_DIR, and every output CSV parses with a constant
column count. stdlib only."""
import filecmp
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


check(abs(pr.karp_flatt(4.0, 4)) < 1e-12 and abs(pr.karp_flatt(1.0, 4) - 1.0) < 1e-12
      and abs(pr.karp_flatt(2.0, 4) - 1 / 3) < 1e-12 and abs(pr.karp_flatt(0.5, 2) - 3.0) < 1e-12,
      "Karp-Flatt: S=p gives 0, S=1 gives 1, S(4)=2 gives 1/3, S(2)=0.5 gives 3")
check(pr.outcome([True, True], [False]) == "confirmed" and pr.outcome([True, False], [False]) == "inconclusive"
      and pr.outcome([True], [True]) == "falsified" and pr.outcome([None], [False]) == "insufficient data",
      "outcome: confirmed / inconclusive / falsified / insufficient data")


def row(stage, flag, ns=10.0, t="2"):
    return dict(exp="E2", mode="tput", workload="lookup", strategy="striped", stripes="1024", n="10000",
                threads=t, place="spread", busy_flag="1" if flag else "0", ns_per_op=str(ns), stage=stage,
                max_other_busy="0.5" if flag else "0.0")


rows = [row("run", True), row("run", True), row("run", False, t="4"), row("rerun", False, 8.0)]
out, r4 = pr.apply_rerun(rows)
check(len(r4) == 1 and [r["stage"] for r in out] == ["run", "rerun"] and out[0]["threads"] == "4",
      "R4: the rerun replaces only the all-flagged point")
try:
    pr.apply_rerun(rows[2:])
    check(False, "R4: a rerun of a point that was not load-hit is refused")
except SystemExit:
    check(True, "R4: a rerun of a point that was not load-hit is refused")

if len(sys.argv) == 3:
    raw, committed = sys.argv[1], sys.argv[2]
    a, b = tempfile.mkdtemp(), tempfile.mkdtemp()
    script = os.path.join(HERE, "..", "scripts", "process.py")
    for o in (a, b):
        subprocess.run([sys.executable, script, raw, o], check=True)
    names = sorted(os.listdir(a))
    check(filecmp.cmpfiles(a, b, names, shallow=False)[0] == names, f"processing twice is byte-identical ({len(names)} files)")
    # e7_*.csv come from scripts/process_vtune.py (tests/test_process_vtune.py)
    cm = sorted(f for f in os.listdir(committed) if not f.startswith(".") and not f.startswith("e7_"))
    check(cm == names and filecmp.cmpfiles(a, committed, names, shallow=False)[0] == names,
          f"reprocessing the raw data reproduces the committed {committed}")
    import csv
    widths = {}
    for n in names:
        with open(os.path.join(a, n), newline="") as f:
            widths[n] = {len(r) for r in csv.reader(f)}
    check(all(len(w) == 1 for w in widths.values()),
          "every output CSV parses with one column count (fields holding commas are quoted)")

# reports/RESULTS_TABLES.md must be the current rendering of data/processed/
rt = subprocess.run([sys.executable, os.path.join(HERE, "..", "..", "tools", "results_tables.py"),
                     os.path.join(HERE, ".."), "--check"], capture_output=True, text=True)
check(rt.returncode == 0, "reports/RESULTS_TABLES.md matches data/processed/ (tools/results_tables.py --check)")

print(f"test_process: {sum(res)}/{len(res)} passed")
sys.exit(0 if all(res) else 1)
