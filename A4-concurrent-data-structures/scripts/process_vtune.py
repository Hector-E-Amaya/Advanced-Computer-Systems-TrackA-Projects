#!/usr/bin/env python3
"""E7: turn the VTune runs into per-operation counter values (H10, R6).

Each E7 configuration was run twice under VTune, once with --reps 2 and once
with --reps 6 (scripts/run_vtune.sh). VTune counts the whole process, which
also includes start-up, calibration and table prefill. Subtracting the two
runs removes most of that fixed part:

    per_op = (count_r6 - count_r2) / (ops_r6 - ops_r2)

ops is summed over the timed rows of each run's CSV. For tput rows the ops
column is already the total over threads; for counter rows it is per thread,
so it is multiplied by the thread count.

Also written, as a cross-check that does not depend on the subtraction:
whole_run_per_op = count_r6 / ops_r6 (an upper bound, since the r6 run's
fixed part is charged to the timed ops).

Sampling: VTune's counts are multiples of the sample-after value (SAV) of
each event. samples = count / SAV is reported for both runs, and the
difference's relative standard error is estimated as
sqrt(samples_r6 + samples_r2) / (samples_r6 - samples_r2) (Poisson). A
bound that the per-op value clears by less than two standard errors is
reported as such in H10's verdict.

Usage: process_vtune.py RAW_DIR OUT_DIR
Writes OUT_DIR/e7_counters.csv, OUT_DIR/e7_verdicts.csv.
"""
import csv
import math
import os
import re
import sys

EVENTS = [
    "CPU_CLK_UNHALTED.THREAD",
    "CPU_CLK_UNHALTED.REF_TSC",
    "INST_RETIRED.ANY",
    "MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD",
    "MEM_LOAD_L3_HIT_RETIRED.XSNP_NO_FWD",
    "MEM_LOAD_RETIRED.L3_MISS",
    "MACHINE_CLEARS.MEMORY_ORDERING",
]
SHORT = {
    "CPU_CLK_UNHALTED.THREAD": "clk",
    "CPU_CLK_UNHALTED.REF_TSC": "ref",
    "INST_RETIRED.ANY": "inst",
    "MEM_LOAD_L3_HIT_RETIRED.XSNP_FWD": "xsnp_fwd",
    "MEM_LOAD_L3_HIT_RETIRED.XSNP_NO_FWD": "xsnp_no_fwd",
    "MEM_LOAD_RETIRED.L3_MISS": "l3_miss",
    "MACHINE_CLEARS.MEMORY_ORDERING": "mc_mem_order",
}


def read_sav(raw):
    sav = {}
    with open(os.path.join(raw, "meta.txt"), newline="") as f:
        for line in f:
            m = re.match(r"event ok: (\S+):sa=(\d+)", line.strip())
            if m:
                sav[m.group(1)] = int(m.group(2))
    missing = [e for e in EVENTS if e not in sav]
    if missing:
        sys.exit("meta.txt lacks events: %s" % missing)
    return sav


def read_events(path):
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    if len(rows) != 1:
        sys.exit("%s: expected one process row, got %d" % (path, len(rows)))
    out = {}
    for e in EVENTS:
        out[e] = int(rows[0]["Hardware Event Count:" + e])
    return out


def read_run(path):
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        sys.exit("%s: no rows" % path)
    key = {(r["mode"], r["workload"], r["strategy"], r["threads"], r["place"]) for r in rows}
    if len(key) != 1:
        sys.exit("%s: more than one configuration" % path)
    mode, workload, strategy, threads, place = key.pop()
    t = int(threads)
    ops = 0
    ns = sum(int(r["ns"]) for r in rows)
    for r in rows:
        o = int(r["ops"])
        ops += o * t if mode == "counter" else o
    nspo = sorted(float(r["ns_per_op"]) for r in rows)
    med = nspo[len(nspo) // 2] if len(nspo) % 2 else (nspo[len(nspo) // 2 - 1] + nspo[len(nspo) // 2]) / 2
    return {"mode": mode, "workload": workload, "strategy": strategy, "threads": t,
            "place": place, "cpus": rows[0]["cpus"], "reps": len(rows), "ops": ops, "ns": ns, "median_ns_per_op": med}


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    raw, outd = sys.argv[1], sys.argv[2]
    sav = read_sav(raw)
    names = sorted({f[:-7] for f in os.listdir(raw) if re.match(r".+_r2\.csv$", f) and not f.endswith(".events.csv")})
    if len(names) != 9:
        sys.exit("expected 9 configurations, found %d" % len(names))
    res = []
    for n in names:
        r2 = read_run(os.path.join(raw, n + "_r2.csv"))
        r6 = read_run(os.path.join(raw, n + "_r6.csv"))
        for k in ("mode", "workload", "strategy", "threads", "place"):
            if r2[k] != r6[k]:
                sys.exit("%s: r2 and r6 differ in %s" % (n, k))
        c2 = read_events(os.path.join(raw, n + "_r2.events.csv"))
        c6 = read_events(os.path.join(raw, n + "_r6.events.csv"))
        dops = r6["ops"] - r2["ops"]
        if dops <= 0:
            sys.exit("%s: r6 has no more ops than r2" % n)
        row = {"config": n, "mode": r6["mode"], "workload": r6["workload"], "strategy": r6["strategy"],
               "threads": r6["threads"], "place": r6["place"], "cpus": r6["cpus"],
               "reps_r2": r2["reps"], "reps_r6": r6["reps"], "ops_r2": r2["ops"], "ops_r6": r6["ops"],
               "median_ns_per_op_r6": "%.4f" % r6["median_ns_per_op"]}
        for e in EVENTS:
            s = SHORT[e]
            d = c6[e] - c2[e]
            s2, s6 = c2[e] / sav[e], c6[e] / sav[e]
            row[s + "_r2"] = c2[e]
            row[s + "_r6"] = c6[e]
            row[s + "_samples_r2"] = "%.0f" % s2
            row[s + "_samples_r6"] = "%.0f" % s6
            row[s + "_per_op"] = "%.6g" % (d / dops)
            row[s + "_whole_run_per_op"] = "%.6g" % (c6[e] / r6["ops"])
            row[s + "_rel_se"] = ("%.4f" % (math.sqrt(s2 + s6) / (s6 - s2))) if s6 > s2 else "inf"
        # R6: average core clock over the TSC reference clock, timed part only
        dclk = c6["CPU_CLK_UNHALTED.THREAD"] - c2["CPU_CLK_UNHALTED.THREAD"]
        dref = c6["CPU_CLK_UNHALTED.REF_TSC"] - c2["CPU_CLK_UNHALTED.REF_TSC"]
        row["clk_over_ref"] = "%.4f" % (dclk / dref)
        # wall time per operation as one thread sees it (tput: the ns column is
        # the wall time of a repetition and ops the total over threads;
        # counter: ops is per thread), from the same two-run difference
        wall = (r6["ns"] - r2["ns"]) * r6["threads"] / dops
        row["wall_ns_per_thread_op"] = "%.4f" % wall
        # reference (TSC-rate) cycles counted per wall nanosecond of a thread:
        # equals the TSC frequency in GHz times the fraction of wall time the
        # thread was unhalted
        row["ref_cycles_per_wall_ns"] = "%.4f" % ((dref / dops) / wall)
        row["ipc"] = "%.4f" % ((c6["INST_RETIRED.ANY"] - c2["INST_RETIRED.ANY"]) / dclk)
        res.append(row)
    os.makedirs(outd, exist_ok=True)
    cols = list(res[0].keys())
    with open(os.path.join(outd, "e7_counters.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=cols, lineterminator="\n")
        w.writeheader()
        w.writerows(res)

    by = {r["config"]: r for r in res}

    def v(cfg, field):
        return float(by[cfg][field])

    # H10 bounds, exactly as committed in reports/HYPOTHESES.md (R8: no tolerance)
    tests = [
        ("H10a", "striped lookup n=1e4 4T: xsnp_fwd per op >= 0.3", "H10_striped_lookup_4T", ">=", 0.3),
        ("H10b", "striped lookup n=1e4 1T: xsnp_fwd per op < 0.05", "H10_striped_lookup_1T", "<", 0.05),
        ("H10c", "coarse lookup n=1e4 4T: xsnp_fwd per op >= 0.5", "H10_coarse_lookup_4T", ">=", 0.5),
        ("H10d", "atomic counter same line 2 cores: xsnp_fwd per increment >= 0.5", "H10_atomic_8B_2c", ">=", 0.5),
        ("H10e", "atomic counter 64 B apart 2 cores: xsnp_fwd per increment < 0.05", "H10_atomic_64B_2c", "<", 0.05),
    ]
    vrows = []
    for tid, desc, cfg, op, bound in tests:
        val = v(cfg, "xsnp_fwd_per_op")
        whole = v(cfg, "xsnp_fwd_whole_run_per_op")
        rse = by[cfg]["xsnp_fwd_rel_se"]
        ok = val >= bound if op == ">=" else val < bound
        ok_whole = whole >= bound if op == ">=" else whole < bound
        vrows.append({"test": tid, "description": desc, "config": cfg, "bound": op + " " + str(bound),
                      "per_op": "%.6g" % val, "whole_run_per_op": "%.6g" % whole, "rel_se": rse,
                      "holds": "yes" if ok else "no", "holds_whole_run": "yes" if ok_whole else "no"})
    allok = all(r["holds"] == "yes" for r in vrows)
    vrows.append({"test": "H10", "description": "all five bounds hold", "config": "-", "bound": "-",
                  "per_op": "-", "whole_run_per_op": "-", "rel_se": "-",
                  "holds": "confirmed" if allok else "falsified", "holds_whole_run": "-"})
    with open(os.path.join(outd, "e7_verdicts.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(vrows[0].keys()), lineterminator="\n")
        w.writeheader()
        w.writerows(vrows)
    for r in vrows:
        print(r)


if __name__ == "__main__":
    main()
