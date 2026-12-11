#!/usr/bin/env python3
"""test_process.py [RAW_DIR PROCESSED_DIR] - checks scripts/process.py.

Always: the R4 bound, the Wilson interval, the Bloom model port against
the bits per key the C code chose, and the R9 / B3-6 replacements and the
middle-size coverage check, on known inputs. With RAW_DIR and PROCESSED_DIR: processing RAW_DIR twice is
byte-identical and equals the committed PROCESSED_DIR. stdlib only."""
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


check(pr.r4_ok(10000, 1e6, 0.01) and pr.r4_ok(10990, 1e6, 0.01) and not pr.r4_ok(11000, 1e6, 0.01),
      "R4: 5 sd + 5% of Np (10,000 expected: bound 997.5; 10,990 in, 11,000 out)")
lo, hi = pr.wilson(100, 10000)
check(abs(lo - 0.00823) < 2e-5 and abs(hi - 0.01215) < 2e-5, f"Wilson 95% for 100/10,000: {lo:.5f}-{hi:.5f}")
check([pr.bloom_params(t) for t in (0.05, 0.01, 0.001)] == [(6.35, 4), (9.95, 6), (15.55, 9)],
      "Bloom model port picks the bits per key the C code used (6.35, 9.95, 15.55)")


def row(stage, op, flag, ns=10.0, neg="0"):
    return dict(exp="E6" if op == "build" else "E3", op=op, filter="xor", param="8", n="100", neg_share=neg,
                threads="1", load_lo="0", busy_flag="1" if flag else "0", ns_per_op=str(ns), stage=stage,
                failures="0", retries="0", kicks="0")


rows = [row("run", "lookup", True), row("run", "lookup", True), row("run", "lookup", False, neg="0.5"),
        row("rerun", "lookup", False, 8.0)]
out, r9 = pr.apply_rerun(rows)
check(len(r9) == 1 and [r["stage"] for r in out] == ["run", "rerun"], "R9: rerun replaces only the all-flagged point")
try:
    pr.apply_rerun(rows[2:])
    check(False, "R9: a rerun of a point that was not load-hit is refused")
except SystemExit:
    check(True, "R9: a rerun of a point that was not load-hit is refused")
rows = [row("run", "build", False), row("run", "lookup", False), row("build_fix", "build", False, 5.0)]
out = pr.apply_build_fix(rows)
check([r["stage"] for r in out] == ["run", "build_fix"] and out[0]["op"] == "lookup",
      "B3-6: build_fix replaces every build row and nothing else")
rows = [row("run", "build", False), row("build_fix", "build", False, 5.0), row("mid", "build", False, 6.0)]
out = pr.apply_build_fix(rows)
check([r["stage"] for r in out] == ["build_fix", "mid"],
      "B3-6: build_fix leaves the middle-size builds (mid) alone")
mid = [dict(zip(("exp", "op", "filter", "param", "n", "neg_share", "threads"), ln.split()), stage="mid")
       for ln in pr.make_plans.mid_plan()[1:]]
try:
    pr.check_mid(mid)
    check(True, "mid: exactly the 56 points of make_plans.py mid are accepted")
except SystemExit:
    check(False, "mid: exactly the 56 points of make_plans.py mid are accepted")
for name, bad in (("a missing point", mid[1:]), ("a point at another size", mid + [dict(mid[0], n="7969177")])):
    try:
        pr.check_mid(bad)
        check(False, f"mid: {name} is refused")
    except SystemExit:
        check(True, f"mid: {name} is refused")

if len(sys.argv) == 3:
    raw, committed = sys.argv[1], sys.argv[2]
    a, b = tempfile.mkdtemp(), tempfile.mkdtemp()
    script = os.path.join(HERE, "..", "scripts", "process.py")
    for o in (a, b):
        subprocess.run([sys.executable, script, raw, o], check=True)
    names = sorted(os.listdir(a))
    check(filecmp.cmpfiles(a, b, names, shallow=False)[0] == names, f"processing twice is byte-identical ({len(names)} files)")
    cm = sorted(f for f in os.listdir(committed) if not f.startswith("."))
    check(cm == names and filecmp.cmpfiles(a, committed, names, shallow=False)[0] == names,
          f"reprocessing the raw data reproduces the committed {committed}")

# reports/RESULTS_TABLES.md must be the current rendering of data/processed/
rt = subprocess.run([sys.executable, os.path.join(HERE, "..", "..", "tools", "results_tables.py"),
                     os.path.join(HERE, ".."), "--check"], capture_output=True, text=True)
check(rt.returncode == 0, "reports/RESULTS_TABLES.md matches data/processed/ (tools/results_tables.py --check)")

print(f"test_process: {sum(res)}/{len(res)} passed")
sys.exit(0 if all(res) else 1)
