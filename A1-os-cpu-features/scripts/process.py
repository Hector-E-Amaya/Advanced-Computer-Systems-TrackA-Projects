#!/usr/bin/env python3
"""process.py - A1 raw data -> processed CSVs and hypothesis verdicts.

Usage: python scripts/process.py [A1_DIR]   (default: the folder above scripts/)

Reads data/raw/b2_*/ (a1bench sweeps) and data/raw/vt_*/ (VTune reports),
writes data/processed/*.csv. Standard library only, no randomness, fixed
number formats and sorted output, so the same raw data always gives the
same bytes (HYPOTHESES.md rule 11; scripts/test_process.sh checks it).

Rules applied (HYPOTHESES.md):
  rule 2  warm-up rows are dropped; the median of the 11 timed repetitions is
          the only statistic tested; spread = (max - min) / median.
  rule 7  S, B(W), Delta(N), I(N) and the knee, as defined there.
  rule 8  a difference counts only if >= 5% and >= 3 x the larger spread of
          the two points compared; between prediction and falsifier =
          "inconclusive".
  rule 9  per point: do busy-flagged repetitions differ from unflagged ones?
Superseded data: the H1 rows of every b2 run that predates the fma_tp fix
(AI-USE B1-11) are excluded when a later run holds m1_h1_rerun.csv; the same
for R10_fma_tp VTune runs. Excluded rows are listed in excluded.csv.
"""
import csv
import glob
import os
import statistics
import sys

A1 = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else \
    os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RAW = os.path.join(A1, "data", "raw")
OUT = os.path.join(A1, "data", "processed")

TIMING_HEADER = ("exp,kernel,config,n,data_bytes,place,vcpu,ccpu,rep,warmup,pos,accesses,unit,ticks,"
                 "tick_hz,ns,ns_per_access,min_time_ok,migrated,co_migrated,overlap_ok,co_accesses,"
                 "co_rate_per_s,max_other_busy,busy_cpu,busy_flag,avail_mib,seed").split(",")
MIN_EFFECT = 0.05   # rule 8
SPREAD_MULT = 3.0   # rule 8


def f(x, d=4):
    """Fixed-format number; '' for None."""
    return "" if x is None else f"{x:.{d}f}"


def write(name, header, rows):
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, name), "w", newline="") as fh:
        w = csv.writer(fh, lineterminator="\n")
        w.writerow(header)
        for r in rows:
            w.writerow(r)


def rel(p):
    return os.path.relpath(p, A1).replace(os.sep, "/")


# ------------------------------------------------------------------ load
def load_b2():
    """All timed rows of all b2 runs, oldest run first."""
    runs = sorted(d for d in glob.glob(os.path.join(RAW, "b2_*")) if os.path.isdir(d))
    rerun_h1 = [d for d in runs if os.path.exists(os.path.join(d, "m1_h1_rerun.csv"))]
    rows, excluded = [], []
    for d in runs:
        for path in sorted(glob.glob(os.path.join(d, "*.csv"))):
            with open(path, newline="") as fh:
                rd = csv.DictReader(fh)
                if rd.fieldnames != TIMING_HEADER:
                    # not an a1bench timing file (h8_maxalloc.csv is read by the H8 step);
                    # B3-3: reading it as timing data crashed with KeyError 'kernel'
                    if os.path.basename(path) != "h8_maxalloc.csv":
                        raise SystemExit(f"process.py: {rel(path)}: unknown CSV header")
                    continue
                for r in rd:
                    r["_file"] = rel(path)
                    r["_run"] = os.path.basename(d)
                    superseded = (r["kernel"] == "fma_tp" and os.path.basename(path) == "m1_smt.csv"
                                  and any(x > d for x in rerun_h1))
                    if superseded:
                        excluded.append((r["_file"], r["exp"], r["place"], r["rep"],
                                         "fma_tp before fix (AI-USE B1-11); replaced by m1_h1_rerun"))
                        continue
                    rows.append(r)
    return runs, rows, excluded


def point_key(r):
    return (r["_file"], r["exp"], r["kernel"], r["config"], int(r["n"]), int(r["data_bytes"]), r["place"])


def summarize(rows):
    """Per point: median, min, max, spread of ns_per_access over timed reps; rule 9 split."""
    groups = {}
    for r in rows:
        if r["warmup"] != "0":
            continue
        groups.setdefault(point_key(r), []).append(r)
    pts = {}
    for k, rs in groups.items():
        v = [float(r["ns_per_access"]) for r in rs]
        med = statistics.median(v)
        flagged = [float(r["ns_per_access"]) for r in rs if r["busy_flag"] == "1"]
        clean = [float(r["ns_per_access"]) for r in rs if r["busy_flag"] != "1"]
        pts[k] = {
            "reps": len(v), "median": med, "min": min(v), "max": max(v),
            "spread": (max(v) - min(v)) / med,
            "n_flagged": len(flagged),
            "med_flagged": statistics.median(flagged) if flagged else None,
            "med_clean": statistics.median(clean) if clean else None,
            "busy_median": statistics.median(float(r["max_other_busy"]) for r in rs),
            "co_rate": statistics.median(float(r["co_rate_per_s"]) for r in rs),
        }
    return pts


def find(pts, exp, config, place):
    ks = [k for k in pts if k[1] == exp and k[3] == config and k[6] == place]
    if len(ks) != 1:
        raise SystemExit(f"process.py: expected one point {exp} {config} {place}, found {len(ks)}")
    return pts[ks[0]]


def counts(a, b):
    """rule 8: does the difference between points a and b count?"""
    d = abs(a["median"] / b["median"] - 1.0)
    need = max(MIN_EFFECT, SPREAD_MULT * max(a["spread"], b["spread"]))
    return d >= need, need


def vtune_latest():
    """events.csv per VTune run name; a later vt_ run replaces an earlier run of that name.
    H13 runs are left out: their process totals mix the victim with its co-runner
    threads, so they are read per thread by h13_threads()."""
    latest = {}
    for d in sorted(x for x in glob.glob(os.path.join(RAW, "vt_*")) if os.path.isdir(x)):
        for path in glob.glob(os.path.join(d, "*.events.csv")):
            name = os.path.basename(path)[:-len(".events.csv")]
            if not name.startswith("H13_"):
                latest[name] = path
    return latest


def h13_threads():
    """H13 per-thread VTune counts (run_vtune.sh --only H13): one row per placement.
    The victim is the thread that retired the most instructions (the main thread
    runs the victim chase in every placement); every other thread with loads is a
    co-runner thread. Per-load values use the victim's own counts."""
    runs = {}
    for d in sorted(x for x in glob.glob(os.path.join(RAW, "vt_*")) if os.path.isdir(x)):
        for path in glob.glob(os.path.join(d, "H13_*.threads.csv")):
            runs[os.path.basename(path)[:-len(".threads.csv")]] = path
    out = []
    for name in sorted(runs):
        path = runs[name]
        with open(path, newline="") as fh:
            thr = [{k.replace("Hardware Event Count:", ""): v for k, v in r.items()} for r in csv.DictReader(fh)]
        num = lambda r, k: float(r[k])
        thr.sort(key=lambda r: (-num(r, "INST_RETIRED.ANY"), r["TID"]))
        v = thr[0]
        co = [r for r in thr[1:] if num(r, "MEM_INST_RETIRED.ALL_LOADS") > 0]
        with open(path[:-len(".threads.csv")] + ".csv", newline="") as fh:
            timing = list(csv.DictReader(fh))
        timed = [float(r["ns_per_access"]) for r in timing if r["warmup"] == "0"]
        loads = num(v, "MEM_INST_RETIRED.ALL_LOADS")
        walks = num(v, "DTLB_LOAD_MISSES.WALK_COMPLETED")
        clk = num(v, "CPU_CLK_UNHALTED.THREAD")
        co_loads = sum(num(r, "MEM_INST_RETIRED.ALL_LOADS") for r in co)
        co_walks = sum(num(r, "DTLB_LOAD_MISSES.WALK_COMPLETED") for r in co)
        co_l3 = sum(num(r, "MEM_LOAD_RETIRED.L3_MISS") for r in co)
        out.append([name, timing[0]["place"], rel(path), v["TID"], int(loads), int(walks),
                    f(walks / loads, 4), f(num(v, "DTLB_LOAD_MISSES.STLB_HIT") / loads, 4),
                    f(num(v, "DTLB_LOAD_MISSES.WALK_ACTIVE") / walks, 1),
                    f(num(v, "MEM_LOAD_RETIRED.L3_MISS") / loads, 4), f(clk / loads, 1),
                    f(clk / num(v, "CPU_CLK_UNHALTED.REF_TSC"), 3), f(num(v, "INST_RETIRED.ANY") / clk, 3),
                    len(co), f(co_walks / co_loads, 4) if co_loads else "", f(co_l3 / co_loads, 4) if co_loads else "",
                    len(timed), f(statistics.median(timed)), f(min(timed)), f(max(timed)),
                    sum(r["busy_flag"] == "1" for r in timing if r["warmup"] == "0"),
                    min(int(r["avail_mib"]) for r in timing)])
    return out


def vtune_counts(path):
    with open(path, newline="") as fh:
        rec = [r for r in csv.DictReader(fh) if r["Process"] == "a1bench.exe"]
    if len(rec) != 1:
        raise SystemExit(f"process.py: {path}: expected one a1bench.exe row")
    return {k.replace("Hardware Event Count:", ""): float(v) for k, v in rec[0].items()
            if k.startswith("Hardware Event Count:")}


def vtune_clock_ratios():
    return {name: (lambda c: c["CPU_CLK_UNHALTED.THREAD"] / c["CPU_CLK_UNHALTED.REF_TSC"])(vtune_counts(p))
            for name, p in vtune_latest().items()}


# ------------------------------------------------------------------ verdict helpers
def verdict(confirmed, falsified):
    if falsified:
        return "falsified"
    if confirmed:
        return "confirmed"
    return "inconclusive"


def main():
    runs, rows, excluded = load_b2()
    if not rows:
        raise SystemExit("process.py: no b2 data")
    pts = summarize(rows)

    # points.csv: every point
    out = []
    for k in sorted(pts):
        p = pts[k]
        out.append([k[0], k[1], k[2], k[3], k[4], k[5], k[6], p["reps"], f(p["median"]), f(p["min"]),
                    f(p["max"]), f(p["spread"]), p["n_flagged"], f(p["med_clean"]), f(p["med_flagged"]),
                    f(p["busy_median"]), f(p["co_rate"], 1)])
    write("points.csv", ["file", "exp", "kernel", "config", "n", "data_bytes", "place", "reps",
                         "median_ns", "min_ns", "max_ns", "spread", "n_busy_flagged",
                         "median_ns_unflagged", "median_ns_flagged", "median_max_other_busy",
                         "median_co_rate_per_s"], out)
    write("excluded.csv", ["file", "exp", "place", "rep", "reason"], sorted(excluded))

    # rule 9: does the busy flag move the value? The value is the median (rule 2), so a
    # point is "moved" if dropping its busy-flagged repetitions changes the median by at
    # least 5% (rule 8's minimum effect). Needs at least 3 unflagged repetitions;
    # otherwise the point is "rerun" (it must be measured again).
    r9, moved = [], []
    for k in sorted(pts):
        p = pts[k]
        n_c = p["reps"] - p["n_flagged"]
        if p["n_flagged"] == 0:
            d, status = 0.0, "no flagged reps"
        elif p["spread"] < MIN_EFFECT:
            # any subset's median lies in [min, max], so it cannot differ by >= 5%
            d = p["med_clean"] / p["median"] - 1.0 if p["med_clean"] is not None else None
            status = "cannot move (spread < 5%)"
        elif n_c < 3:
            d, status = None, "rerun (fewer than 3 unflagged reps)"
        else:
            d = p["med_clean"] / p["median"] - 1.0
            status = "moved" if abs(d) >= MIN_EFFECT else "not moved"
        if status.startswith("rerun") or status == "moved":
            moved.append(k)
        r9.append([k[0], k[1], k[3], k[4], k[6], p["reps"], p["n_flagged"], f(p["median"]),
                   f(p["med_clean"]), f(p["med_flagged"]), f(d), status])
    write("rule9_busy.csv", ["file", "exp", "config", "n", "place", "reps", "n_busy_flagged",
                             "median_all", "median_unflagged", "median_flagged",
                             "unflagged_vs_all", "status"], r9)

    # rule 9 reruns (plans/rule9_rerun.plan, exp prefix R9_): rerun median vs original
    r9r = []
    for k in sorted(pts):
        if not k[1].startswith("R9_"):
            continue
        orig = [o for o in pts if o[1] == k[1][3:] and o[3] == k[3] and o[6] == k[6]]
        for o in orig:
            d = pts[k]["median"] / pts[o]["median"] - 1.0
            r9r.append([o[0], k[0], k[1][3:], k[3], k[4], k[6], f(pts[o]["median"]), f(pts[k]["median"]),
                        f(d), pts[k]["n_flagged"], "changed" if abs(d) >= MIN_EFFECT else "same within 5%"])
    write("rule9_rerun.csv", ["original_file", "rerun_file", "exp", "config", "n", "place",
                              "original_median", "rerun_median", "rerun_vs_original",
                              "rerun_n_busy_flagged", "status"], r9r)

    # allocation repeatability (plans/e2a_repeat.plan, exp prefix Rep_)
    # Each allocation's Delta, next to the planned E2a run and the interaction run's alone point.
    rep = []
    for k in sorted(pts):
        if k[1].startswith("Rep_") and k[3] == "4k:page":
            c = find(pts, k[1], "2m:packed", "alone")
            rep.append([k[0], k[1], k[4], f(pts[k]["median"]), f(pts[k]["spread"]), f(c["median"]),
                        f(pts[k]["median"] - c["median"])])
    for exp in ("E2a_4k_n1536", "E2a_4k_n6144", "I_n1536", "I_n6144"):
        t, c = find(pts, exp, "4k:page", "alone"), find(pts, exp, "2m:packed", "alone")
        rep.append(["(planned run)", exp, int(exp.split("_n")[1]), f(t["median"]), f(t["spread"]),
                    f(c["median"]), f(t["median"] - c["median"])])
    write("alloc_repeat.csv", ["file", "exp", "n", "test_median_ns", "test_spread", "control_median_ns",
                               "delta_ns"], rep)

    # H8: large pages over the session (holder status at boot, maxalloc late in a session)
    h8 = []
    for d in runs:
        meta = os.path.join(d, "meta.txt")
        if os.path.exists(meta):
            for line in open(meta):
                if line.startswith("holder: "):
                    h8.append([rel(meta), "holder at boot (one section)", line[len("holder: "):].strip()])
        ma = os.path.join(d, "h8_maxalloc.csv")
        if os.path.exists(ma):
            with open(ma, newline="") as fh:
                for r in csv.DictReader(fh):
                    h8.append([rel(ma), f"{r['mode']} {r['size_mib']} MiB {r['result']}",
                               f"avail {r['avail_mib_before']} MiB; {r['detail']}"])
    write("h8_large_pages.csv", ["file", "what", "detail"], h8)

    verdicts = []

    # ---------------------------------------------------------- M1: H1-H4
    m1 = []
    m1_spec = [("H1", "H1_fma_tp", "none"), ("H2", "H2_fma_lat", "none"),
               ("H3", "H3_chase_dram_64M", "2m:packed"), ("H4", "H4_stream_64M", "4k")]
    S = {}
    for h, exp, cfg in m1_spec:
        a = find(pts, exp, cfg, "alone")
        for pl in ("sibling", "other"):
            c = find(pts, exp, cfg, pl)
            s = c["median"] / a["median"]
            cnt, need = counts(c, a)
            S[(h, pl)] = s
            m1.append([h, exp, cfg, pl, f(a["median"]), f(c["median"]), f(s), f(a["spread"]),
                       f(c["spread"]), f(need), "yes" if cnt else "no"])
    # rule 10: S in cycles = S x (clock with co-runner / clock alone), clocks from VTune's
    # CPU_CLK_UNHALTED.THREAD / REF_TSC of the R10 run of the same kernel and placement.
    clk = vtune_clock_ratios()
    r10 = {"H1": "R10_fma_tp", "H2": "R10_fma_lat", "H3": "R10_chase64M", "H4": "R10_stream64M"}
    for row in m1:
        a, c = clk.get(f"{r10[row[0]]}_alone"), clk.get(f"{r10[row[0]]}_{row[3]}")
        row.extend([f(a, 3), f(c, 3), f(float(row[6]) * c / a) if a and c else ""])
    write("m1_slowdown.csv", ["hyp", "exp", "config", "place", "alone_median_ns", "corun_median_ns",
                              "S", "alone_spread", "corun_spread", "rule8_threshold",
                              "difference_counts", "clk_per_ref_alone", "clk_per_ref_corun",
                              "S_cycles"], m1)
    s_sib, s_oth = S[("H1", "sibling")], S[("H1", "other")]
    verdicts.append(["H1", f"S_sibling={f(s_sib, 3)} S_other={f(s_oth, 3)}",
                     "sibling 1.7-2.1, other <= 1.15", "sibling < 1.5 or other > 1.15",
                     verdict(1.7 <= s_sib <= 2.1 and s_oth <= 1.15, s_sib < 1.5 or s_oth > 1.15)])
    s_sib = S[("H2", "sibling")]
    verdicts.append(["H2", f"S_sibling={f(s_sib, 3)} S_other={f(S[('H2', 'other')], 3)}",
                     "sibling <= 1.10", "sibling > 1.20", verdict(s_sib <= 1.10, s_sib > 1.20)])
    s_sib, s_oth = S[("H3", "sibling")], S[("H3", "other")]
    verdicts.append(["H3", f"S_sibling={f(s_sib, 3)} S_other={f(s_oth, 3)}",
                     "both <= 1.15", "either > 1.30",
                     verdict(s_sib <= 1.15 and s_oth <= 1.15, s_sib > 1.30 or s_oth > 1.30)])
    s_sib, s_oth = S[("H4", "sibling")], S[("H4", "other")]
    diff = abs(s_sib / s_oth - 1.0)
    verdicts.append(["H4", f"S_sibling={f(s_sib, 3)} S_other={f(s_oth, 3)} differ={f(diff, 3)}",
                     "both >= 1.30, within 10% of each other",
                     "both < 1.15, or differ by > 10%",
                     verdict(s_sib >= 1.30 and s_oth >= 1.30 and diff <= 0.10,
                             (s_sib < 1.15 and s_oth < 1.15) or diff > 0.10)])

    # ---------------------------------------------------------- E2a: H5-H7
    def e2a_series(prefix, test_cfg):
        ser = []
        for k in pts:
            if k[1].startswith(prefix) and k[3] == test_cfg:
                n = k[4]
                t = pts[k]
                c = find(pts, k[1], "2m:packed", "alone")
                ser.append((n, t, c))
        return sorted(ser, key=lambda x: x[0])

    def knees(ser):
        """rule 7 knee: the smallest N whose Delta rises above the Delta at the previous N
        (the plateau) by more than the rule 8 threshold, taken relative to the control's time
        per access, and stays above it at the next two N. A point with fewer than two
        following N cannot be confirmed. Consecutive confirmed rises (a climb with no new
        plateau) are one knee, reported at its first interval."""
        found = []
        for i in range(1, len(ser) - 2):
            n0, t0, c0 = ser[i - 1]
            base = t0["median"] - c0["median"]
            ok = True
            for j in (i, i + 1, i + 2):
                n1, t1, c1 = ser[j]
                need = max(MIN_EFFECT, SPREAD_MULT * max(t0["spread"], t1["spread"])) * c1["median"]
                if (t1["median"] - c1["median"]) - base < need:
                    ok = False
                    break
            if ok:
                n1, t1, c1 = ser[i]
                found.append((n0, n1, (t1["median"] - c1["median"]) - base))
        out, last = [], None
        for kn in found:
            if last is not None and kn[0] == last:
                last = kn[1]
                continue
            out.append(kn)
            last = kn[1]
        return out

    e2a_rows = []
    series = {"4k": e2a_series("E2a_4k_", "4k:page"), "2m": e2a_series("E2a_2m_", "2m:page")}
    # H7 extension (plans/e2a_2m_ext.plan): the planned 2 MiB series ends at N = 64, one size
    # after the expected knee, so rule 7 cannot confirm a knee at (32,48]. The extension
    # repeats the series up to N = 96 in one run; when present, H7 uses it.
    ext = e2a_series("E2a2x_2m_", "2m:page")
    if ext:
        series["2m_ext"] = ext
    for name, ser in series.items():
        for n, t, c in ser:
            d = t["median"] - c["median"]
            e2a_rows.append([name, n, f(t["median"]), f(t["spread"]), f(c["median"]), f(c["spread"]),
                             f(d), f(d / c["median"])])
    write("e2a_delta.csv", ["pages", "n", "test_median_ns", "test_spread", "control_median_ns",
                            "control_spread", "delta_ns", "delta_rel_to_control"], e2a_rows)
    kn_rows = []
    kn = {}
    for name, ser in series.items():
        kn[name] = knees(ser)
        for a, b, step in kn[name]:
            kn_rows.append([name, a, b, f(step)])
    write("e2a_knees.csv", ["pages", "last_n_below", "first_n_above", "step_ns"], kn_rows)

    def in_interval(k, lo, hi):
        # the knee interval (a, b] must lie inside [lo, hi]
        return lo <= k[0] and k[1] <= hi

    k4 = kn["4k"]
    ser4 = series["4k"]
    below_first = [(n, t, c) for n, t, c in ser4 if n <= 48]
    zero_ok = all(abs(t["median"] - c["median"]) <
                  max(MIN_EFFECT, SPREAD_MULT * max(t["spread"], c["spread"])) * c["median"]
                  for n, t, c in below_first)
    first = [k for k in k4 if in_interval(k, 48, 96)]
    second = [k for k in k4 if in_interval(k, 1536, 3072)]
    others = [k for k in k4 if k not in first and k not in second]
    desc = "knees " + "; ".join(f"({a},{b}] step {f(s, 2)} ns" for a, b, s in k4)
    verdicts.append(["H5", desc + f"; Delta 0 below N=48: {'yes' if zero_ok else 'no'}",
                     "knees in [48,96] and [1536,3072] only; Delta ~0 below first",
                     "a knee missing, a knee elsewhere, or Delta != 0 below first",
                     verdict(bool(first) and bool(second) and not others and zero_ok,
                             not first or not second or bool(others) or not zero_ok)])
    if first and second:
        ratio = second[0][2] / first[0][2]
        verdicts.append(["H6", f"step2/step1 = {f(second[0][2], 2)}/{f(first[0][2], 2)} = {f(ratio, 2)}",
                         ">= 3", "< 2", verdict(ratio >= 3, ratio < 2)])
    else:
        verdicts.append(["H6", "no pair of knees", ">= 3", "< 2", "not testable"])
    h7 = "2m_ext" if "2m_ext" in kn else "2m"
    k2 = kn[h7]
    ser2 = series[h7]
    zero2 = all(abs(t["median"] - c["median"]) <
                max(MIN_EFFECT, SPREAD_MULT * max(t["spread"], c["spread"])) * c["median"]
                for n, t, c in ser2 if n < 24)
    in2 = [k for k in k2 if in_interval(k, 24, 48)]
    desc = f"series {h7}: knees " + ("; ".join(f"({a},{b}] step {f(s, 2)} ns" for a, b, s in k2) or "none")
    desc += f"; Delta 0 below N=24: {'yes' if zero2 else 'no'}"
    if h7 == "2m" and not in2:
        v7 = "inconclusive (rule 7 needs two sizes after a rise; the plan ends at N=64)"
    else:
        v7 = verdict(bool(in2) and zero2, not in2 or not zero2)
    verdicts.append(["H7", desc, "knee in [24,48], Delta ~0 below 24",
                     "no knee in [24,48], or Delta != 0 below 24", v7])

    # ---------------------------------------------------------- E2b: H9
    e2b = []
    B = {}
    for exp, w in (("E2b_64K", "64K"), ("E2b_64M", "64M"), ("E2b_128M", "128M")):
        t = find(pts, exp, "4k:packed", "alone")
        c = find(pts, exp, "2m:packed", "alone")
        b = t["median"] / c["median"]
        cnt, need = counts(t, c)
        B[w] = b
        e2b.append([w, f(t["median"]), f(t["spread"]), f(c["median"]), f(c["spread"]), f(b), f(need),
                    "yes" if cnt else "no"])
    write("e2b_benefit.csv", ["W", "median_4k_ns", "spread_4k", "median_2m_ns", "spread_2m", "B",
                              "rule8_threshold", "difference_counts"], e2b)
    verdicts.append(["H9", f"B(64K)={f(B['64K'], 3)} B(64M)={f(B['64M'], 3)} B(128M)={f(B['128M'], 3)}",
                     "B(64K) 0.95-1.05; B >= 1.20 at 64M and 128M",
                     "B(64K) outside 0.95-1.05, or B(128M) < 1.10",
                     verdict(0.95 <= B["64K"] <= 1.05 and B["64M"] >= 1.20 and B["128M"] >= 1.20,
                             not 0.95 <= B["64K"] <= 1.05 or B["128M"] < 1.10)])

    # ---------------------------------------------------------- interaction: H11-H13
    inter = []
    I = {}
    for n in (512, 1536, 6144):
        exp = f"I_n{n}"
        ta, ca = find(pts, exp, "4k:page", "alone"), find(pts, exp, "2m:packed", "alone")
        for pl in ("sibling", "other"):
            tp, cp = find(pts, exp, "4k:page", pl), find(pts, exp, "2m:packed", pl)
            s4, sc = tp["median"] / ta["median"], cp["median"] / ca["median"]
            i = s4 / sc
            # additive view (post hoc, labelled in the report): extra translation time per access
            extra = (tp["median"] - cp["median"]) - (ta["median"] - ca["median"])
            I[(n, pl)] = i
            inter.append([n, pl, f(ta["median"]), f(tp["median"]), f(ca["median"]), f(cp["median"]),
                          f(s4), f(sc), f(i), f(ta["median"] - ca["median"]), f(tp["median"] - cp["median"]),
                          f(extra)])
    write("interaction.csv", ["n", "place", "alone_4k_ns", "corun_4k_ns", "alone_ctrl_ns", "corun_ctrl_ns",
                              "S_4k", "S_ctrl", "I", "delta_alone_ns", "delta_corun_ns",
                              "extra_delta_ns"], inter)
    i_s, i_o = I[(1536, "sibling")], I[(1536, "other")]
    verdicts.append(["H11", f"I_sibling={f(i_s, 3)} I_other={f(i_o, 3)}",
                     "I_sibling >= 1.20, I_other 0.95-1.05", "I_sibling < 1.10, or I_other outside 0.95-1.05",
                     verdict(i_s >= 1.20 and 0.95 <= i_o <= 1.05, i_s < 1.10 or not 0.95 <= i_o <= 1.05)])
    i_s = I[(512, "sibling")]
    verdicts.append(["H12", f"I_sibling={f(i_s, 3)}", "0.95-1.05", "outside 0.95-1.05",
                     verdict(0.95 <= i_s <= 1.05, not 0.95 <= i_s <= 1.05)])
    i_s = I[(6144, "sibling")]
    verdicts.append(["H13", f"I_sibling={f(i_s, 3)}", "<= 1.10", "> 1.20", verdict(i_s <= 1.10, i_s > 1.20)])

    # ---------------------------------------------------------- VTune: H10, rule 10
    latest = vtune_latest()
    vt = []
    V = {}
    for name in sorted(latest):
        r = vtune_counts(latest[name])
        clk, ref = r["CPU_CLK_UNHALTED.THREAD"], r["CPU_CLK_UNHALTED.REF_TSC"]
        inst, loads = r["INST_RETIRED.ANY"], r["MEM_INST_RETIRED.ALL_LOADS"]
        walks, stlb = r["DTLB_LOAD_MISSES.WALK_COMPLETED"], r["DTLB_LOAD_MISSES.STLB_HIT"]
        V[name] = (walks / loads, stlb / loads)
        vt.append([name, rel(latest[name]), int(clk), int(ref), int(inst), int(loads), int(walks), int(stlb),
                   f(clk / ref, 3), f(inst / clk, 3), f(walks / loads, 4), f(stlb / loads, 4)])
    write("vtune.csv", ["run", "file", "clk_thread", "clk_ref_tsc", "inst_retired", "loads",
                        "dtlb_walks", "stlb_hits", "clk_per_ref", "ipc", "walks_per_load",
                        "stlb_hits_per_load"], vt)
    if V:
        between = [V[f"H10_4k_n{n}"][0] for n in (512, 1024, 1536)]
        at8k = V["H10_4k_n8192"][0]
        verdicts.append(["H10", "walks/load N=512,1024,1536: " + ",".join(f(x, 4) for x in between)
                         + f"; N=8192: {f(at8k, 4)}",
                         "between knees < 0.1; N=8192 >= 0.5", "between >= 0.1, or N=8192 < 0.5",
                         verdict(max(between) < 0.1 and at8k >= 0.5, max(between) >= 0.1 or at8k < 0.5)])

    h13 = h13_threads()
    write("h13_threads.csv", ["run", "place", "file", "victim_tid", "victim_loads", "victim_walks",
                              "walks_per_load", "stlb_hits_per_load", "walk_active_cycles_per_walk",
                              "l3_miss_per_load", "cycles_per_load", "clk_per_ref", "ipc",
                              "co_threads", "co_walks_per_load", "co_l3_miss_per_load",
                              "timed_reps", "median_ns_per_access", "min_ns_per_access",
                              "max_ns_per_access", "busy_flagged_reps", "min_avail_mib"], h13)

    boot = [x for x in h8 if x[1].startswith("holder at boot")]
    late = [x for x in h8 if x[1].startswith("single") or x[1].startswith("chunks")]
    if boot and late:
        verdicts.append(["H8", "holder: " + boot[0][2] + "; late (pool off): " +
                         "; ".join(f"{x[1]} ({x[2].split(';')[0]})" for x in late),
                         ">= 256 MiB in one buffer right after boot; 1450 later, well before free memory runs out",
                         "< 64 MiB right after a fresh boot",
                         "inconclusive (256 MiB at 18 s uptime; AI-USE B1-7 records a 64 MiB refusal at 4 min)"])
    verdicts.sort(key=lambda v: int(v[0][1:]))
    write("verdicts.csv", ["hyp", "measured", "prediction", "falsified_if", "verdict"], verdicts)
    print(f"process.py: {len(rows)} rows from {len(runs)} b2 runs, {len(excluded)} excluded, "
          f"{len(pts)} points, {len(vt)} VTune runs, rule 9: {len(moved)} points to rerun or moved -> {rel(OUT)}")
    for v in verdicts:
        print(f"  {v[0]}: {v[4]} ({v[1]})")


if __name__ == "__main__":
    main()
