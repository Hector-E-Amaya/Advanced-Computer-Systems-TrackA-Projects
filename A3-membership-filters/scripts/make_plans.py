#!/usr/bin/env python3
"""make_plans.py OUT.plan - the A3 measurement plan (stdlib only, deterministic).

Sizes are floor(0.95 x a power of two) (996,147; 3,984,588; 7,969,177 keys)
so the cuckoo filter, whose slot count is the next power of two at or above
N / 0.95, sits at the same 95% load at every size (rounding up instead
gave 3,984,589 and 7,969,178, which need one slot more than 2^22 and 2^23,
so the table doubled to 47.5% load: AI bug B3-4); Bloom and XOR use the same key counts. The PDF's
"1M, 5M, 10M" is an example "scaled to available memory"; these are the
nearest sizes at equal cuckoo load (A3 HYPOTHESES, R6).

  python3 make_plans.py OUT.plan             the plan
  python3 make_plans.py rerun RUN.csv RUN.plan OUT.plan
      rule R9 (A2 gate finding G2-1): the plan lines, unchanged and in plan
      order, of every point whose rows in RUN.csv are ALL busy-flagged.
  python3 make_plans.py build RUN.plan OUT.plan
      gate finding B3-6: the E6 build lines of RUN.plan, unchanged and in
      order, to be measured again with the parameter search out of the
      timed region (scripts/rerun_build.sh).
  python3 make_plans.py mid OUT.plan
      the middle-size extension (scripts/run_mid.sh): the E6 build and E3
      lookup and latency points at N2 = 3,984,588, which the main plan
      measured at N1 and N3 only. Same line format and order per filter
      as the main plan (build, then lookup and latency per negative share).
"""
import csv
import sys

N = [int(0.95 * 2 ** p) for p in (20, 22, 23)]  # 996147, 3984588, 7969177
SMALL, MID, BIG = N[0], N[1], N[2]
CONFIGS = [("bloom", "0.05"), ("bloom", "0.01"), ("bloom", "0.001"), ("xor", "8"), ("xor", "16"),
           ("cuckoo", "8"), ("cuckoo", "12"), ("cuckoo", "16")]
NEG = ["0", "0.5", "0.9"]


def plan():
    L = ["# A3 plan: EXP OP FILTER PARAM N NEG THREADS"]
    for f, p in CONFIGS:
        for n in N:
            L.append(f"E2 space {f} {p} {n} 0 1")
        for n in (SMALL, BIG):
            L.append(f"E6 build {f} {p} {n} 0 1")
            for neg in NEG:
                L.append(f"E3 lookup {f} {p} {n} {neg} 1")
                L.append(f"E3 latency {f} {p} {n} {neg} 1")
        for t in (2, 4, 8):
            L.append(f"E5 lookup {f} {p} {BIG} 0.5 {t}")
    for p in ("8", "12", "16"):
        L.append(f"E4 insdel cuckoo {p} {1 << 22} 0 1")
    return L


def mid_plan():
    L = ["# A3 middle-size extension: E3 and E6 at N2 = %d" % MID]
    for f, p in CONFIGS:
        L.append(f"E6 build {f} {p} {MID} 0 1")
        for neg in NEG:
            L.append(f"E3 lookup {f} {p} {MID} {neg} 1")
            L.append(f"E3 latency {f} {p} {MID} {neg} 1")
    return L


def plan_key(line):
    e, op, f, p, n, neg, t = line.split()
    return (e, op, f, p, int(n), float(neg), int(t))


def row_key(r):
    """CSV row -> plan key; insdel writes its rows as op insert / delete"""
    op = "insdel" if r["op"] in ("insert", "delete") else r["op"]
    return (r["exp"], op, r["filter"], r["param"], int(r["n"]), float(r["neg_share"]), int(r["threads"]))


def rerun_plan(run_csv, run_plan):
    flags = {}
    with open(run_csv, newline="") as f:
        for r in csv.DictReader(f):
            flags.setdefault(row_key(r), []).append(r["busy_flag"] == "1")
    hit = {k for k, v in flags.items() if all(v)}
    with open(run_plan) as f:
        lines = [ln.strip() for ln in f if ln.strip() and not ln.startswith("#")]
    keys = {plan_key(ln) for ln in lines}
    if keys != set(flags):
        sys.exit("make_plans: the CSV's points are not the plan's points")
    return ["# R9 rerun: points with every row busy-flagged"] + [ln for ln in lines if plan_key(ln) in hit]


def write(path, lines):
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    if len(sys.argv) == 2:
        write(sys.argv[1], plan())
    elif len(sys.argv) == 3 and sys.argv[1] == "mid":
        write(sys.argv[2], mid_plan())
    elif len(sys.argv) == 4 and sys.argv[1] == "build":
        with open(sys.argv[2]) as f:
            ls = [ln.strip() for ln in f if ln.split()[:2] == ["E6", "build"]]
        write(sys.argv[3], ["# B3-6 build rerun: the E6 lines of " + sys.argv[2].replace("\\", "/").split("/")[-1]] + ls)
    elif len(sys.argv) == 5 and sys.argv[1] == "rerun":
        write(sys.argv[4], rerun_plan(sys.argv[2], sys.argv[3]))
    else:
        sys.exit(__doc__)
