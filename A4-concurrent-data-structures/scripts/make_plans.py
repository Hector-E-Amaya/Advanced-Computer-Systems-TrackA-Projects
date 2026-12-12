#!/usr/bin/env python3
"""make_plans.py - the A4 plans (experiments E2-E6 of REPORT sections 3-5).

  make_plans.py OUT.plan                      the whole sweep
  make_plans.py rerun RUN.csv RUN.plan OUT    rule R4: the plan lines whose
                                              repetitions in RUN.csv were all
                                              busy-flagged (may be empty)

Plan line: EXP MODE WORKLOAD STRATEGY STRIPES N THREADS PLACE (see a4bench.c).
"""
import csv
import sys

NS = [10_000, 100_000, 1_000_000]
THREADS = [1, 2, 4, 8]
WORKLOADS = ["lookup", "insert", "update", "mixed"]


def lines():
    out = []
    # E2: coarse vs striped, every workload, size and thread count
    for w in WORKLOADS:
        for n in NS:
            for s, k in (("coarse", 1), ("striped", 1024)):
                for t in THREADS:
                    out.append(f"E2 tput {w} {s} {k} {n} {t} spread")
    # E3: reader-writer coarse lock (lookup at every n; mixed at the ends)
    for n in NS:
        for t in THREADS:
            out.append(f"E3 tput lookup coarse_rw 1 {n} {t} spread")
    for n in (NS[0], NS[-1]):
        for t in THREADS:
            out.append(f"E3 tput mixed coarse_rw 1 {n} {t} spread")
    # E4a: counters, plain and atomic, 8 / 64 / 128 bytes apart
    for kind in ("plain", "atomic"):
        for stride in (8, 64, 128):
            for t, place in ((1, "spread"), (2, "spread"), (2, "smt"), (4, "spread")):
                out.append(f"E4a counter {stride} {kind} - - {t} {place}")
    # E4b: padded vs unpadded stripes, 16 and 1024 stripes
    for k in (16, 1024):
        for s in ("striped", "striped_unpad"):
            for t in THREADS:
                out.append(f"E4b tput update {s} {k} 100000 {t} spread")
    # E5: one shared atomic count
    for w in ("lookup", "update"):
        for t in THREADS:
            out.append(f"E5 tput {w} striped_gsize 1024 100000 {t} spread")
    # E6: latency percentiles
    for w in ("lookup", "mixed"):
        for s, k in (("coarse", 1), ("striped", 1024)):
            for n in (NS[0], NS[-1]):
                for t in (1, 4, 8):
                    out.append(f"E6 lat {w} {s} {k} {n} {t} spread")
    return out


def plan_key(fields):
    return tuple(fields[:8])


def row_key(r):
    return (r["exp"], r["mode"], r["workload"], r["strategy"], r["stripes"], r["n"], r["threads"], r["place"])


def rerun(run_csv, run_plan, out):
    reps = {}
    with open(run_csv, newline="") as f:
        for r in csv.DictReader(f):
            reps.setdefault(row_key(r), []).append(r["busy_flag"] == "1")
    keep = []
    with open(run_plan) as f:
        for ln in f:
            s = ln.strip()
            if not s or s.startswith("#"):
                continue
            k = plan_key(s.split())
            if k not in reps:
                sys.exit(f"make_plans: plan line has no rows in {run_csv}: {s}")
            if all(reps[k]):
                keep.append(s)
    with open(out, "w", newline="\n") as f:
        f.write("# R4 rerun: points whose repetitions were all busy-flagged\n")
        for s in keep:
            f.write(s + "\n")
    print(f"make_plans: {len(keep)} point(s) to rerun -> {out}")


def main(argv):
    if len(argv) == 2:
        ls = lines()
        assert len(ls) == len(set(ls)), "duplicate plan lines"
        with open(argv[1], "w", newline="\n") as f:
            f.write("# A4 sweep (scripts/make_plans.py): E2-E6\n")
            for s in ls:
                f.write(s + "\n")
        print(f"make_plans: {len(ls)} points -> {argv[1]}")
    elif len(argv) == 5 and argv[1] == "rerun":
        rerun(argv[2], argv[3], argv[4])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv)
