#!/usr/bin/env python3
"""process.py RAW_DIR OUT_DIR - turn one A4 measurement run into the
processed tables and the hypothesis verdicts (stdlib only; byte-identical
output for the same input: fixed row order, fixed number formats, LF).

RAW_DIR is data/raw/b2_<time>/ from run_batch2.sh: run.csv and, if any
point was load-hit, rerun.csv (rule R4: a rerun point replaces the
original whatever it shows; the rerun must cover exactly the points whose
repetitions were all busy-flagged). OUT_DIR gets:

  points.csv      every point: repetitions, median (R1), spread, flagged
                  and untestable repetitions, unflagged median (R4)
  r4_rerun.csv    (only after a rerun) each load-hit point before and after
  e2_scaling.csv  ns per op, speedup S(p) and Karp-Flatt e(p) (R5) for
                  every workload, strategy, n and thread count (E2, E3)
  e4a_counters.csv ns per increment and the ratio to 64-byte spacing
  e4b_padding.csv unpadded / padded stripes at 16 and 1024 stripes
  e5_gsize.csv    one shared count (striped_gsize) / per-stripe counts
  e6_latency.csv  p50 / p95 / p99 per operation, net of the timer
  bimodal.csv     post-hoc (not pre-registered): throughput points whose
                  sorted repetitions split at a gap >= 10% of the median,
                  with each mode's median ns/op and thread imbalance
  bimodal_reps.csv every repetition of those points, in sweep order
  checks.csv      rows, points, migrations, flags, spread, correctness
  verdicts.csv    H1-H9, with the verdict from unflagged repetitions only;
                  H10 points to e7_verdicts.csv (scripts/process_vtune.py)

Verdicts: "confirmed" when every prediction bound holds, "falsified" when
any falsifier bound is crossed, "inconclusive" when neither (a value lies
between a prediction and its falsifier), "insufficient data" when an
unflagged-only median has fewer than 3 repetitions. Rule and hypothesis
numbers refer to reports/HYPOTHESES.md.
"""
import csv
import math
import os
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_plans  # noqa: E402

HEADER = ("exp,mode,workload,strategy,stripes,stride,n,threads,place,cpus,rep,pos,rounds,ops,ns,ns_per_op,mops,"
          "thread_imbalance,hit_rate,ins_ok,era_ok,size_after,refills,p50_ns,p95_ns,p99_ns,timer_p50_ns,"
          "timer_p99_ns,migrated,max_other_busy,busy_cpu,busy_flag,avail_mib,seed")
KEYF = ("exp", "mode", "workload", "strategy", "stripes", "n", "threads", "place")
NS = make_plans.NS
WORKLOADS = make_plans.WORKLOADS
N1, N2, N3 = NS


def g(x, nd=4):
    """fixed formatting for every number written"""
    if x is None:
        return ""
    if isinstance(x, bool):
        return "1" if x else "0"
    if isinstance(x, int):
        return str(x)
    if x != x or x in (math.inf, -math.inf):
        return "nan" if x != x else ("inf" if x > 0 else "-inf")
    return f"{x:.{nd}g}"


def write(path, header, rows):
    """CSV with LF endings; a field holding a comma or quote is quoted"""
    with open(path, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(header)
        for r in rows:
            w.writerow([x if isinstance(x, str) else g(x) for x in r])


def karp_flatt(s, p):
    """R5: e(p) = (1/S - 1/p) / (1 - 1/p)"""
    if s is None or s <= 0 or p < 2:
        return None
    return (1.0 / s - 1.0 / p) / (1.0 - 1.0 / p)


def outcome(pred, fals):
    """pred: list of booleans (prediction bounds hold); fals: list of
    booleans (falsifier crossed). None anywhere -> insufficient data."""
    if any(x is None for x in pred + fals):
        return "insufficient data"
    if any(fals):
        return "falsified"
    return "confirmed" if all(pred) else "inconclusive"


# ---- loading ----

def key_of(r):
    return tuple(r[k] for k in KEYF)


def read(path, stage):
    with open(path, newline="") as f:
        head = f.readline().strip()
        if head != HEADER:
            sys.exit(f"process: {path}: unexpected header")
        f.seek(0)
        rows = list(csv.DictReader(f))
    for i, r in enumerate(rows):
        r["stage"] = stage
        r["seq"] = i  # row order in the file = time order within the stage
    return rows


def apply_rerun(rows):
    """R4: the rerun replaces every point whose run repetitions were all
    flagged, and must cover exactly those points."""
    run = {}
    for r in rows:
        if r["stage"] == "run":
            run.setdefault(key_of(r), []).append(r["busy_flag"] == "1")
    hit = {k for k, v in run.items() if all(v)}
    got = {key_of(r) for r in rows if r["stage"] == "rerun"}
    if got != hit:
        sys.exit(f"process: rerun covers {len(got)} points, {len(hit)} were load-hit (they must match)")
    before = collect([r for r in rows if r["stage"] == "run" and key_of(r) in hit])
    after = collect([r for r in rows if r["stage"] == "rerun"])
    r4 = []
    for k in sorted(after):
        a, b = before[k], after[k]
        r4.append(list(k) + [len(a.rows), a.med(), len(b.rows), b.med(), b.flagged(),
                             b.med() / a.med() if a.med() else None])
    return [r for r in rows if not (r["stage"] == "run" and key_of(r) in hit)], r4


class Point:
    def __init__(self):
        self.rows = []

    def vals(self, unflagged=False, col="ns_per_op"):
        return [float(r[col]) for r in self.rows if not (unflagged and r["busy_flag"] == "1")]

    def med(self, unflagged=False, col="ns_per_op"):
        v = self.vals(unflagged, col)
        if unflagged and len(v) < 3:
            return None
        return statistics.median(v) if v else None

    def flagged(self):
        return sum(r["busy_flag"] == "1" for r in self.rows)

    def untestable(self):
        """repetitions whose busy check could not be made: no CPU outside
        the run (8 threads), or a window shorter than one clock tick"""
        return sum(float(r["max_other_busy"]) < 0 for r in self.rows)


def collect(rows):
    pts = {}
    for r in rows:
        pts.setdefault(key_of(r), Point()).rows.append(r)
    return pts


# ---- tables ----

def tput_key(exp, w, s, k, n, t):
    return (exp, "tput", w, s, str(k), str(n), str(t), "spread")


STRIPES = {"coarse": 1, "coarse_rw": 1, "striped": 1024, "striped_unpad": 1024, "striped_gsize": 1024}


def scaling_rows(pts):
    """E2 and E3 throughput points: ns per op, S(p) against the same
    strategy at 1 thread, and e(p) at p = 2 and 4 (R5)."""
    out = []
    combos = [("E2", w, s) for w in WORKLOADS for s in ("coarse", "striped")]
    combos += [("E3", "lookup", "coarse_rw"), ("E3", "mixed", "coarse_rw")]
    for exp, w, s in combos:
        for n in NS:
            k1 = tput_key(exp, w, s, STRIPES[s], n, 1)
            if k1 not in pts:
                continue
            for t in make_plans.THREADS:
                k = tput_key(exp, w, s, STRIPES[s], n, t)
                p = pts[k]
                m, mu = p.med(), p.med(True)
                b, bu = pts[k1].med(), pts[k1].med(True)
                sp = b / m
                spu = None if bu is None or mu is None else bu / mu
                e = karp_flatt(sp, t) if t in (2, 4) else None
                eu = karp_flatt(spu, t) if t in (2, 4) else None
                out.append([exp, w, s, n, t, len(p.rows), m, 1e3 / m, sp, e, p.flagged(), spu, eu,
                            p.med(False, "thread_imbalance"), p.med(False, "hit_rate")])
    return out


def pearson(x, y):
    mx, my = statistics.fmean(x), statistics.fmean(y)
    sx = sum((a - mx) ** 2 for a in x) ** 0.5
    sy = sum((b - my) ** 2 for b in y) ** 0.5
    if sx == 0 or sy == 0:
        return None
    return sum((a - mx) * (b - my) for a, b in zip(x, y)) / (sx * sy)


def bimodal_rows(pts):
    """Post-hoc (not pre-registered) mode split of throughput points.
    Sort the repetitions by ns/op and cut at the largest gap between
    neighbours. A point is listed when that gap is >= 10% of the median and
    each side holds >= 2 repetitions. For each side: count, median ns/op,
    median thread_imbalance (slowest / fastest thread), flagged count, and
    mean row number in run.csv (time order: 0 = first row); plus Pearson r of ns/op against thread_imbalance over all
    repetitions of the point."""
    out = []
    for k in sorted(pts):
        if k[1] != "tput" or k[0] == "E4a":
            continue
        rs = sorted(pts[k].rows, key=lambda r: float(r["ns_per_op"]))
        v = [float(r["ns_per_op"]) for r in rs]
        m = statistics.median(v)
        gaps = [(v[i + 1] - v[i], i) for i in range(len(v) - 1)]
        gap, i = max(gaps)
        lo, hi = rs[:i + 1], rs[i + 1:]
        if gap / m < 0.10 or len(lo) < 2 or len(hi) < 2:
            continue
        med = lambda rr, c: statistics.median(float(r[c]) for r in rr)
        mean = lambda rr, c: statistics.fmean(float(r[c]) for r in rr)
        out.append(list(k) + [len(rs), gap / m, len(lo), len(hi), med(lo, "ns_per_op"), med(hi, "ns_per_op"),
                              med(hi, "ns_per_op") / med(lo, "ns_per_op"), med(lo, "thread_imbalance"),
                              med(hi, "thread_imbalance"),
                              pearson(v, [float(r["thread_imbalance"]) for r in rs]),
                              mean(lo, "seq"), mean(hi, "seq"),
                              sum(r["busy_flag"] == "1" for r in lo), sum(r["busy_flag"] == "1" for r in hi)])
    return out


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    raw, outd = argv[1], argv[2]
    os.makedirs(outd, exist_ok=True)
    rows = read(os.path.join(raw, "run.csv"), "run")
    r4 = None
    if os.path.exists(os.path.join(raw, "rerun.csv")):
        rows += read(os.path.join(raw, "rerun.csv"), "rerun")
        rows, r4 = apply_rerun(rows)
        write(os.path.join(outd, "r4_rerun.csv"), KEYF + ("reps_before", "median_before", "reps_after",
              "median_after", "flagged_after", "after_over_before"), r4)
    pts = collect(rows)

    # checks
    plan = [tuple(s.split()) for s in make_plans.lines()]
    missing = [p for p in plan if p not in pts]
    extra = [k for k in pts if k not in plan]
    if missing or extra:
        sys.exit(f"process: {len(missing)} plan points without rows, {len(extra)} rows not in the plan")
    chk = []
    tp = [p for k, p in pts.items() if k[1] != "lat"]
    spreads = []
    for p in tp:
        v = p.vals()
        m = statistics.median(v)
        spreads.append((max(v) - min(v)) / m)
    chk.append(["rows", len(rows)])
    chk.append(["points", len(pts)])
    chk.append(["points_in_plan", len(plan)])
    chk.append(["reps_min", min(len(p.rows) for p in pts.values())])
    chk.append(["points_with_14_reps", sum(len(p.rows) == 14 for p in pts.values())])
    chk.append(["migrated_rows", sum(int(r["migrated"]) for r in rows)])
    chk.append(["busy_flagged_rows", sum(r["busy_flag"] == "1" for r in rows)])
    chk.append(["busy_untestable_rows", sum(float(r["max_other_busy"]) < 0 for r in rows)])
    chk.append(["points_all_flagged", sum(p.flagged() == len(p.rows) for p in pts.values())])
    chk.append(["r4_rerun_points", 0 if r4 is None else len(r4)])
    chk.append(["tput_points_spread_over_10pct", sum(s > 0.10 for s in spreads)])
    chk.append(["tput_spread_median", statistics.median(spreads)])
    chk.append(["tput_spread_max", max(spreads)])
    chk.append(["min_ms_per_rep", min(float(r["ns"]) for r in rows if r["mode"] != "lat") / 1e6])
    short = {key_of(r) for r in rows if r["mode"] != "lat" and float(r["ns"]) < 100e6}
    chk.append(["reps_under_100ms", sum(r["mode"] != "lat" and float(r["ns"]) < 100e6 for r in rows)])
    chk.append(["points_with_reps_under_100ms", len(short)])
    chk.append(["avail_mib_min", min(int(r["avail_mib"]) for r in rows)])
    bad_size = 0
    for r in rows:
        if r["mode"] == "tput" and r["workload"] in ("lookup", "update", "mixed"):
            n = int(r["n"])
            # a fresh prefilled table of n keys; size_after = n + inserts - erases (R3)
            if int(r["size_after"]) != n + int(r["ins_ok"]) - int(r["era_ok"]) and r["workload"] != "insert":
                bad_size += 1
    chk.append(["size_identity_failures", bad_size])
    chk.append(["seed_values", len({r["seed"] for r in rows})])
    write(os.path.join(outd, "checks.csv"), ("check", "value"), chk)

    prow = []
    for k in sorted(pts):
        p = pts[k]
        v = sorted(p.vals())
        m = statistics.median(v)
        prow.append(list(k) + [len(v), m, (v[-1] - v[0]) / m if m else None, 1e3 / m if m else None,
                               p.flagged(), p.untestable(), p.med(True)])
    write(os.path.join(outd, "points.csv"), KEYF + ("reps", "median_ns_per_op", "spread", "mops", "flagged_reps",
          "busy_untestable_reps", "median_unflagged"), prow)

    sc = scaling_rows(pts)
    write(os.path.join(outd, "e2_scaling.csv"), ("exp", "workload", "strategy", "n", "threads", "reps",
          "median_ns_per_op", "mops", "speedup", "karp_flatt", "flagged_reps", "speedup_unflagged",
          "karp_flatt_unflagged", "thread_imbalance", "hit_rate"), sc)

    e4a = []
    for kind in ("plain", "atomic"):
        for t, place in (("1", "spread"), ("2", "spread"), ("2", "smt"), ("4", "spread")):
            base = pts[("E4a", "counter", "64", kind, "-", "-", t, place)].med()
            for stride in ("8", "64", "128"):
                p = pts[("E4a", "counter", stride, kind, "-", "-", t, place)]
                e4a.append([kind, int(stride), int(t), place, p.med(), p.med() / base, p.flagged(),
                            p.med(True)])
    write(os.path.join(outd, "e4a_counters.csv"), ("kind", "stride_bytes", "threads", "place", "ns_per_increment",
          "ratio_to_64", "flagged_reps", "ns_unflagged"), e4a)

    e4b = []
    for k in (16, 1024):
        for t in make_plans.THREADS:
            a = pts[tput_key("E4b", "update", "striped", k, N2, t)]
            b = pts[tput_key("E4b", "update", "striped_unpad", k, N2, t)]
            e4b.append([k, t, a.med(), b.med(), b.med() / a.med(), a.flagged() + b.flagged()])
    write(os.path.join(outd, "e4b_padding.csv"), ("stripes", "threads", "padded_ns_per_op", "unpadded_ns_per_op",
          "unpadded_over_padded", "flagged_reps"), e4b)

    e5 = []
    for w in ("lookup", "update"):
        for t in make_plans.THREADS:
            a = pts[tput_key("E2", w, "striped", 1024, N2, t)]
            b = pts[tput_key("E5", w, "striped_gsize", 1024, N2, t)]
            e5.append([w, t, a.med(), b.med(), b.med() / a.med(), a.flagged() + b.flagged()])
    write(os.path.join(outd, "e5_gsize.csv"), ("workload", "threads", "striped_ns_per_op", "gsize_ns_per_op",
          "gsize_over_striped", "flagged_reps"), e5)

    e6 = []
    for w in ("lookup", "mixed"):
        for s in ("coarse", "striped"):
            for n in (N1, N3):
                for t in (1, 4, 8):
                    p = pts[("E6", "lat", w, s, str(STRIPES[s]), str(n), str(t), "spread")]
                    e6.append([w, s, n, t, len(p.rows)] + [p.med(False, c) for c in
                              ("ns_per_op", "p50_ns", "p95_ns", "p99_ns", "timer_p50_ns", "timer_p99_ns")] +
                              [p.untestable()])
    write(os.path.join(outd, "e6_latency.csv"), ("workload", "strategy", "n", "threads", "reps", "mean_ns_per_op",
          "p50_ns", "p95_ns", "p99_ns", "timer_p50_ns", "timer_p99_ns", "busy_untestable_reps"), e6)

    bm = bimodal_rows(pts)
    write(os.path.join(outd, "bimodal.csv"), KEYF + ("reps", "gap_rel", "low_reps", "high_reps", "low_median",
          "high_median", "high_over_low", "imb_low", "imb_high", "pearson_ns_imb", "low_seq_mean",
          "high_seq_mean", "low_flagged", "high_flagged"), bm)
    bkeys = {tuple(str(x) for x in b[:len(KEYF)]) for b in bm}
    brep = [list(k) + [r["rep"], r["seq"], float(r["ns_per_op"]), float(r["thread_imbalance"]), r["busy_flag"]]
            for k in sorted(bkeys) for r in sorted(pts[k].rows, key=lambda r: r["seq"])]
    write(os.path.join(outd, "bimodal_reps.csv"), KEYF + ("rep", "row", "ns_per_op", "thread_imbalance",
          "busy_flag"), brep)

    va, vu = verdicts(pts, False), verdicts(pts, True)
    vrows = [[h, claim, meas, v, u, "1" if v != u else "0"]
             for (h, claim, meas, v), (_, _, _, u) in zip(va, vu)]
    write(os.path.join(outd, "verdicts.csv"), ("hypothesis", "claim", "measured", "verdict",
          "verdict_unflagged_only", "load_sensitive"), vrows)


# ---- verdicts ----

def verdicts(pts, uf):
    """uf: medians from unflagged repetitions only (R4)."""
    def ns(exp, w, s, n, t, col="ns_per_op"):
        p = pts.get(tput_key(exp, w, s, STRIPES[s], n, t))
        return None if p is None else p.med(uf, col)

    def sp(exp, w, s, n, t):
        a, b = ns(exp, w, s, n, 1), ns(exp, w, s, n, t)
        return None if a is None or b is None else a / b

    def le(x, y):
        return None if x is None else x <= y

    def ge(x, y):
        return None if x is None else x >= y

    def lt(x, y):
        return None if x is None else x < y

    def gt(x, y):
        return None if x is None else x > y

    def r(x, nd=3):
        return "n/a" if x is None else f"{x:.{nd}g}"

    out = []
    # H1 coarse
    pred, fals, txt = [], [], []
    for w in WORKLOADS:
        part = []
        for n in (N1, N2):
            for t in (2, 4):
                s = sp("E2", w, "coarse", n, t)
                pred.append(le(s, 1.0))
                fals.append(gt(s, 1.1))
                part.append(r(s))
        s = sp("E2", w, "coarse", N3, 4)
        pred.append(le(s, 1.3))
        fals.append(gt(s, 1.5))
        txt.append(f"{w} S(2)/S(4) 1e4 {part[0]}/{part[1]}, 1e5 {part[2]}/{part[3]}, 1e6 S(4) {r(s)}")
    out.append(("H1", "coarse: S(2),S(4) <= 1.0 at 1e4,1e5; S(4) <= 1.3 at 1e6", "; ".join(txt),
                outcome(pred, fals)))
    # H2 striped
    pred, fals, txt = [], [], []
    for w in WORKLOADS:
        s = sp("E2", w, "striped", N3, 4)
        pred.append(ge(s, 2.5))
        fals.append(lt(s, 2.5))
        txt.append(f"{w} 1e6 S(4) {r(s)}")
    a, b = sp("E2", "lookup", "striped", N1, 4), sp("E2", "lookup", "striped", N3, 4)
    lower = None if a is None or b is None else a < b
    pred += [le(a, 2.5), lower]
    fals += [gt(a, 3.0), None if lower is None else not lower]
    txt.append(f"lookup S(4) 1e4 {r(a)} vs 1e6 {r(b)}")
    out.append(("H2", "striped: S(4) >= 2.5 at 1e6 (all); lookup S(4) at 1e4 <= 2.5 and below 1e6", "; ".join(txt),
                outcome(pred, fals)))
    # H3 SMT
    a, b = ns("E2", "lookup", "striped", N3, 4), ns("E2", "lookup", "striped", N3, 8)
    gain = None if a is None or b is None else a / b - 1
    out.append(("H3", "striped lookup 1e6: 4 -> 8 threads gains >= 15%", f"gain {r(gain)}",
                outcome([ge(gain, 0.15)], [lt(gain, 0.05)])))
    # H4 reader-writer lock
    pred, fals, txt = [], [], []
    for n in NS:
        s = sp("E3", "lookup", "coarse_rw", n, 4)
        rw, st = ns("E3", "lookup", "coarse_rw", n, 4), ns("E2", "lookup", "striped", n, 4)
        x = None if rw is None or st is None else rw / st
        pred += [le(s, 1.5), ge(x, 2.0)]
        fals += [gt(s, 2.0), lt(x, 2.0)]
        txt.append(f"{n}: rw S(4) {r(s)}, rw/striped {r(x)}")
    rw, co = ns("E3", "lookup", "coarse_rw", N3, 4), ns("E2", "lookup", "coarse", N3, 4)
    x = None if rw is None or co is None else rw / co
    pred.append(lt(x, 1.0))
    fals.append(gt(x, 1.0))
    txt.append(f"1e6 4T rw/coarse {r(x)}")
    out.append(("H4", "lookup: coarse_rw S(4) <= 1.5; striped >= 2x coarse_rw (4T); rw faster than coarse at 1e6",
                "; ".join(txt), outcome(pred, fals)))
    # H5 counters

    def cn(stride, kind, t, place):
        p = pts.get(("E4a", "counter", str(stride), kind, "-", "-", str(t), place))
        return None if p is None else p.med(uf)

    def ratio(a, b):
        return None if a is None or b is None else a / b

    c = {
        "atomic 2 cores 8/64": (ratio(cn(8, "atomic", 2, "spread"), cn(64, "atomic", 2, "spread")), ">=3"),
        "atomic 4 cores 8/64": (ratio(cn(8, "atomic", 4, "spread"), cn(64, "atomic", 4, "spread")), ">=3"),
        "atomic smt 8/64": (ratio(cn(8, "atomic", 2, "smt"), cn(64, "atomic", 2, "smt")), "<=1.5"),
        "atomic 2 cores 128/64": (ratio(cn(128, "atomic", 2, "spread"), cn(64, "atomic", 2, "spread")), "1+-0.1"),
        "plain 2 cores 8/64": (ratio(cn(8, "plain", 2, "spread"), cn(64, "plain", 2, "spread")), "<=1.5"),
        "plain 4 cores 8/64": (ratio(cn(8, "plain", 4, "spread"), cn(64, "plain", 4, "spread")), "<=1.5"),
    }
    pred = []
    for v, b in c.values():
        if v is None:
            pred.append(None)
        elif b == ">=3":
            pred.append(v >= 3)
        elif b == "<=1.5":
            pred.append(v <= 1.5)
        else:
            pred.append(abs(v - 1) <= 0.10)
    out.append(("H5", "atomic same-line >= 3x (2 and 4 cores); SMT <= 1.5x; 128 vs 64 within 10%; plain <= 1.5x",
                "; ".join(f"{k} {r(v)}" for k, (v, _) in c.items()),
                outcome(pred, [None if x is None else not x for x in pred])))
    # H6 padding

    def pad(k):
        a = pts[tput_key("E4b", "update", "striped", k, N2, 4)].med(uf)
        b = pts[tput_key("E4b", "update", "striped_unpad", k, N2, 4)].med(uf)
        return None if a is None or b is None else b / a

    x16, x1k = pad(16), pad(1024)
    d1k = None if x1k is None else abs(x1k - 1)
    out.append(("H6", "update 1e5 4T: unpadded/padded >= 1.15 at S=16; within 5% at S=1024",
                f"S=16 {r(x16)}; S=1024 {r(x1k)}",
                outcome([ge(x16, 1.15), le(d1k, 0.05)], [lt(x16, 1.05), gt(d1k, 0.10)])))
    # H7 shared count

    def gs(w, t):
        a = ns("E2", w, "striped", N2, t)
        p = pts.get(tput_key("E5", w, "striped_gsize", 1024, N2, t))
        b = None if p is None else p.med(uf)
        return None if a is None or b is None else b / a

    u4, u1 = gs("update", 4), gs("update", 1)
    lk = [gs("lookup", t) for t in make_plans.THREADS]
    dl = [None if x is None else abs(x - 1) for x in lk]
    d1 = None if u1 is None else abs(u1 - 1)
    out.append(("H7", "1e5: gsize/striped update 4T >= 1.20; lookup within 5% (all T); update 1T within 10%",
                f"update 4T {r(u4)}; update 1T {r(u1)}; lookup 1/2/4/8T {'/'.join(r(x) for x in lk)}",
                outcome([ge(u4, 1.20), le(d1, 0.10)] + [le(x, 0.05) for x in dl],
                        [lt(u4, 1.10), gt(d1, 0.10)] + [gt(x, 0.05) for x in dl])))
    # H8 Karp-Flatt
    pred, fals, cw = [], [], []
    for w in WORKLOADS:
        for n in NS:
            e = karp_flatt(sp("E2", w, "coarse", n, 4), 4)
            pred.append(ge(e, 0.8))
            fals.append(lt(e, 0.5))
            cw.append(e)
    st = {w: karp_flatt(sp("E2", w, "striped", N3, 4), 4) for w in ("lookup", "mixed")}
    for e in st.values():
        pred.append(le(e, 0.15))
        fals.append(gt(e, 0.3))
    el = karp_flatt(sp("E2", "lookup", "striped", N1, 4), 4)
    pred.append(ge(el, 0.15))
    fals.append(lt(el, 0.05))
    cmin = None if None in cw else min(cw)
    out.append(("H8", "e(4): coarse >= 0.8; striped 1e6 lookup,mixed <= 0.15; striped lookup 1e4 >= 0.15",
                f"coarse min {r(cmin)}; striped 1e6 lookup {r(st['lookup'])} mixed {r(st['mixed'])}; "
                f"striped lookup 1e4 {r(el)}", outcome(pred, fals)))
    # H9 tail latency (the busy check is not possible for most of these windows: see checks)

    def p99(s, n, t):
        p = pts.get(("E6", "lat", "mixed", s, str(STRIPES[s]), str(n), str(t), "spread"))
        return None if p is None else p.med(uf, "p99_ns")

    a = ratio(p99("coarse", N1, 4), p99("coarse", N1, 1))
    b = ratio(p99("striped", N3, 4), p99("striped", N3, 1))
    c8 = ratio(p99("coarse", N1, 8), p99("coarse", N1, 4))
    out.append(("H9", "mixed p99: coarse 1e4 4T/1T >= 5; striped 1e6 4T/1T <= 3; coarse 8T >= 4T",
                f"coarse 1e4 4T/1T {r(a)}; striped 1e6 4T/1T {r(b)}; coarse 1e4 8T/4T {r(c8)}",
                outcome([ge(a, 5), le(b, 3), ge(c8, 1.0)], [lt(a, 3), gt(b, 5), lt(c8, 1.0)])))
    # H10 uses the VTune runs (E7), not this sweep: scripts/process_vtune.py
    # writes its measured values and verdict to e7_verdicts.csv
    out.append(("H10", "XSNP_FWD per op (E7, VTune)", "from the E7 VTune runs: see e7_verdicts.csv",
                "see e7_verdicts.csv"))
    return out


if __name__ == "__main__":
    main(sys.argv)
