#!/usr/bin/env python3
"""test_make_plans.py - the A3 plan and the R9 rerun selection (stdlib only).
Prints PASS/FAIL lines and "test_make_plans: P/T passed"; exit 1 on failure."""
import csv
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MP = os.path.join(HERE, "..", "scripts", "make_plans.py")
res = []


def check(ok, name):
    res.append(ok)
    print(("PASS " if ok else "FAIL ") + name)


def lines(path):
    with open(path) as f:
        return [ln.strip() for ln in f if ln.strip() and not ln.startswith("#")]


tmp = tempfile.mkdtemp()
pl = os.path.join(tmp, "a.plan")
subprocess.run([sys.executable, MP, pl], check=True)
subprocess.run([sys.executable, MP, os.path.join(tmp, "full.plan")], check=True)
check(len(lines(pl)) == 163 and all(len(ln.split()) == 7 for ln in lines(pl)), "plan: 163 points, 7 fields")

with open(pl, "w") as f:
    f.write("E3 lookup xor 8 996147 0.5 1\nE3 lookup xor 8 996147 0 1\nE4 insdel cuckoo 8 4194304 0 1\n"
            "E5 lookup bloom 0.01 7969177 0.5 4\n")
F = ["exp", "op", "filter", "param", "n", "neg_share", "threads", "busy_flag"]
rows = [("E3", "lookup", "xor", "8", "996147", "0.5", "1", "1"), ("E3", "lookup", "xor", "8", "996147", "0.5", "1", "1"),
        ("E3", "lookup", "xor", "8", "996147", "0", "1", "1"), ("E3", "lookup", "xor", "8", "996147", "0", "1", "0"),
        ("E4", "insert", "cuckoo", "8", "4194304", "0", "1", "1"), ("E4", "delete", "cuckoo", "8", "4194304", "0", "1", "1"),
        ("E5", "lookup", "bloom", "0.01", "7969177", "0.5", "4", "0")]
cp = os.path.join(tmp, "a.csv")
with open(cp, "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(F)
    w.writerows(rows)
rp = os.path.join(tmp, "r.plan")
subprocess.run([sys.executable, MP, "rerun", cp, pl, rp], check=True)
got = lines(rp)
check(got == ["E3 lookup xor 8 996147 0.5 1", "E4 insdel cuckoo 8 4194304 0 1"],
      f"R9: only all-flagged points (insert/delete rows map to insdel), plan order ({got})")
with open(cp, "a", newline="") as f:
    csv.writer(f).writerow(("E3", "lookup", "xor", "16", "996147", "0", "1", "0"))
bad = subprocess.run([sys.executable, MP, "rerun", cp, pl, rp], capture_output=True)
check(bad.returncode != 0, "R9: a CSV point that is not in the plan is an error")
mp = os.path.join(tmp, "mid.plan")
subprocess.run([sys.executable, MP, "mid", mp], check=True)
mid = lines(mp)
main = lines(os.path.join(tmp, "full.plan"))
check(len(mid) == 56 and all(ln.split()[4] == "3984588" for ln in mid)
      and {(ln.split()[0], ln.split()[1]) for ln in mid} == {("E6", "build"), ("E3", "lookup"), ("E3", "latency")},
      "mid: 56 points, all at N2 = 3984588, E6 build and E3 lookup/latency only")
as_n3 = [ln.replace(" 3984588 ", " 7969177 ") for ln in mid]
check([ln for ln in main if ln in set(as_n3)] == as_n3,
      "mid: the same lines, in the same order, as the main plan's N3 E3/E6 points")
print(f"test_make_plans: {sum(res)}/{len(res)} passed")
sys.exit(0 if all(res) else 1)
