#!/usr/bin/env python3
"""process.py RAW_DIR OUT_DIR - turn one A3 measurement run into the
processed tables and the hypothesis verdicts (stdlib only; byte-identical
output for the same input: fixed row order, fixed number formats, LF).

RAW_DIR is data/raw/b2_<time>/ from run_batch2.sh: run.csv and, if any
point was load-hit, rerun.csv (rule R9: a rerun point replaces the
original whatever it shows; the rerun must cover exactly the points whose
rows were all busy-flagged), and build_fix.csv after rerun_build.sh (gate
finding B3-6: it replaces every E6 build point), and mid.csv after
run_mid.sh (the middle-size extension: E3 and E6 at N2, added to the
tables; it must cover exactly the points of make_plans.py mid, and it is
not used by any verdict). OUT_DIR gets:

  points.csv      every timed point: repetitions, median ns per op (R1),
                  spread, Mops/s, flagged repetitions, unflagged median (R7)
  r9_rerun.csv    (only after a rerun) each load-hit point before and after
  e2_accuracy.csv FPR with its 95% Wilson interval, the model FPR, the R4
                  bound, bits per entry, the BPE model, space overhead
  e3_lookup.csv   1-thread throughput by filter, size and negative share
  e3_latency.csv  p50/p95/p99 net of the timer (R5), timer p99
  e4_insdel.csv   cuckoo insert/delete throughput and evictions per 5% band
  e5_threads.csv  throughput and speedup at 1, 2, 4, 8 threads
  e6_build.csv    build time per key, XOR retries, cuckoo evictions, and
                  repetitions whose build refused inserts
  checks.csv      rows, points, migrations, flagged rows, spread, per stage
  verdicts.csv    H1-H8, with the verdict from unflagged repetitions only

Rule numbers refer to reports/HYPOTHESES.md.
"""
import csv
import math
import os
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_plans  # noqa: E402

HEADER = ("exp,op,filter,param,n,neg_share,threads,cpus,load_lo,load_hi,rep,pos,calls,ops,ns,"
          "ns_per_op,mops,bytes,bits_per_entry,false_pos,negatives,fpr,p50_ns,p95_ns,p99_ns,"
          "timer_p50_ns,timer_p99_ns,kicks,failures,retries,migrated,max_other_busy,busy_cpu,"
          "busy_flag,avail_mib,seed")
CONFIGS = [(f, p) for f, p in make_plans.CONFIGS]
N1, N2, N3 = make_plans.N
NEG = (0.0, 0.5, 0.9)
SLOTS = 1 << 22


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
    with open(path, "w", newline="\n") as f:
        f.write(",".join(header) + "\n")
        for r in rows:
            f.write(",".join(x if isinstance(x, str) else g(x) for x in r) + "\n")


# ---- models (HYPOTHESES.md "Models"), a port of filters.c ----

def block_fpr(t, k):
    m = 512.0
    pj = [1.0] + [0.0] * 16
    for i in range(1, k + 1):
        for j in range(i, 0, -1):
            pj[j] = pj[j] * j / m + pj[j - 1] * (m - j + 1) / m
        pj[0] = 0.0
    fpr = 0.0
    for j in range(1, k + 1):
        tot, c = 0.0, 1.0
        for l in range(j + 1):
            tot += (-c if l & 1 else c) * (1.0 - l / m) ** t
            c = c * (j - l) / (l + 1)
        fpr += pj[j] * tot
    return fpr


def bloom_model_fpr(bpk, k):
    lam = 512.0 / bpk
    hi = int(lam + 12.0 * math.sqrt(lam) + 60.0)
    lp, fpr = -lam, 0.0
    for i in range(hi + 1):
        if i > 0:
            lp += math.log(lam) - math.log(i)
        fpr += math.exp(lp) * block_fpr(i * k, k)
    return fpr


def bloom_params(target):
    for step in range(20, 64 * 20 + 1):
        b = step / 20.0
        k0 = int(round(b * 0.6931)) - 3  # lround: b * 0.6931 is never at .5 here
        for kk in range(max(k0, 1), min(k0 + 6, 16) + 1):
            if bloom_model_fpr(b, kk) <= target:
                return b, kk
    return 64.0, 16


def model(filt, param, n, load):
    """(model FPR, model BPE) for one configuration at n keys"""
    if filt == "bloom":
        bpk, k = bloom_params(float(param))
        blocks = math.ceil(n * bpk / 512.0)
        return bloom_model_fpr(bpk, k), blocks * 512.0 / n
    f = int(param)
    if filt == "xor":
        return 2.0 ** -f, None  # 1.23 f + 32 slots of slack, compared to the measured value
    return 2 * 4 * load / (2.0 ** f - 1), f / load


def r4_ok(fp, negs, p):
    mu = negs * p
    return abs(fp - mu) <= 5 * math.sqrt(mu * (1 - p)) + 0.05 * mu


def wilson(fp, negs, z=1.959964):
    ph = fp / negs
    d = 1 + z * z / negs
    c = (ph + z * z / (2 * negs)) / d
    h = z * math.sqrt(ph * (1 - ph) / negs + z * z / (4 * negs * negs)) / d
    return max(0.0, c - h), c + h


# ---- reading, R9 ----

def read_rows(raw):
    rows = []
    for stage in ("run", "rerun", "build_fix", "mid"):
        p = os.path.join(raw, stage + ".csv")
        if not os.path.exists(p):
            if stage in ("rerun", "build_fix", "mid"):
                continue
            sys.exit(f"process: missing {p}")
        with open(p, newline="") as f:
            if f.readline().rstrip("\r\n") != HEADER:
                sys.exit(f"process: {p}: unexpected header")
            f.seek(0)
            for r in csv.DictReader(f):
                if r["migrated"] != "0":
                    sys.exit(f"process: migrated row in {stage}: {make_plans.row_key(r)}")
                if r["op"] in ("build", "space", "insert") and r["failures"] != "0":
                    pass  # reported (H6, H8); a3bench already stops on a false negative
                r["stage"] = stage
                rows.append(r)
    return rows


def apply_build_fix(rows):
    """B3-6: build_fix.csv replaces every E6 build point of run/rerun"""
    fix = {make_plans.row_key(r) for r in rows if r["stage"] == "build_fix"}
    if not fix:
        return rows
    old = {make_plans.row_key(r) for r in rows if r["stage"] in ("run", "rerun") and r["op"] == "build"}
    if fix != old or any(r["op"] != "build" for r in rows if r["stage"] == "build_fix"):
        sys.exit("process: build_fix.csv does not cover exactly the E6 build points")
    return [r for r in rows if r["stage"] in ("build_fix", "mid") or r["op"] != "build"]


def check_mid(rows):
    """the middle-size extension must cover exactly the points of make_plans.py mid"""
    got = {make_plans.row_key(r) for r in rows if r["stage"] == "mid"}
    if got and got != {make_plans.plan_key(ln) for ln in make_plans.mid_plan()[1:]}:
        sys.exit("process: mid.csv does not cover exactly the points of make_plans.py mid")


def apply_rerun(rows):
    """R9: rerun points replace the load-hit points of run.csv"""
    if not any(r["stage"] == "rerun" for r in rows):
        return rows, None
    fl = {}
    for r in rows:
        if r["stage"] == "run":
            fl.setdefault(make_plans.row_key(r), []).append(r["busy_flag"] == "1")
    hit = {k for k, v in fl.items() if all(v)}
    again = {make_plans.row_key(r) for r in rows if r["stage"] == "rerun"}
    if again != hit:
        sys.exit("process: rerun.csv does not cover exactly the load-hit points")
    before = [r for r in rows if r["stage"] == "run" and make_plans.row_key(r) in hit]
    after = [r for r in rows if r["stage"] == "rerun"]
    pb, pa = collect(before), collect(after)
    r9 = []
    for k in sorted(pa, key=sort_key):
        a, b = pb[k], pa[k]
        r9.append(list(k) + [len(a.ns), a.med(), len(b.ns), b.med(), sum(1 for _, x in b.ns if x),
                             b.med() / a.med() if a.med() else None])
    return [r for r in rows if not (r["stage"] == "run" and make_plans.row_key(r) in hit)], r9


KEYF = ("exp", "op", "filter", "param", "n", "neg_share", "threads", "load_lo")


def key_of(r):
    return (r["exp"], r["op"], r["filter"], r["param"], int(r["n"]), float(r["neg_share"]), int(r["threads"]),
            float(r["load_lo"]) if r["op"] in ("insert", "delete") else 0.0)


def sort_key(k):
    return k


class Point:
    def __init__(self):
        self.ns = []   # (ns_per_op, flagged)
        self.rows = []

    def med(self, unflagged=False, col="ns_per_op"):
        v = [float(r[col]) for r in self.rows if not (unflagged and r["busy_flag"] == "1")]
        if unflagged and len(v) < 3:
            return None
        return statistics.median(v) if v else None


def collect(rows):
    pts = {}
    for r in rows:
        if r["op"] == "space":
            continue
        p = pts.setdefault(key_of(r), Point())
        p.ns.append((float(r["ns_per_op"]), r["busy_flag"] == "1"))
        p.rows.append(r)
    return pts


# ---- verdicts ----

def verdicts(pts, space, uf):
    """uf: medians from unflagged repetitions only (R7). Returns rows
    (hypothesis, claim, measured, verdict)."""
    def med(exp, op, f, p, n, neg, t, load=0.0, col="ns_per_op"):
        pt = pts.get((exp, op, f, p, n, neg, t, load))
        return None if pt is None else pt.med(uf, col)

    def mops(*a):
        v = med(*a)
        return None if not v else 1e3 / v

    def verdict(conds):
        if any(c is None for c in conds):
            return "insufficient data"
        return "confirmed" if all(conds) else "falsified"

    def r(x, nd=3):
        return "n/a" if x is None else f"{x:.{nd}g}"

    out = []
    # H1
    bad = [f"{f}{p}@{n}" for (f, p, n), s in sorted(space.items()) if not s["r4"]]
    out.append(("H1", "every FPR agrees with its model (R4) at all sizes",
                f"{len(space) - len(bad)}/{len(space)} within R4" + (f"; outside: {' '.join(bad)}" if bad else ""),
                verdict([not bad])))
    # H2: order xor < cuckoo16 < cuckoo12 < every bloom < cuckoo8 (2% slack), per size
    viol, worst = [], {}
    for n in make_plans.N:
        o = {f"{f}{p}": space[(f, p, n)]["overhead"] for f, p in CONFIGS}
        blooms = [k for k in o if k.startswith("bloom")]
        pairs = [(a, "cuckoo16") for a in ("xor8", "xor16")] + [("cuckoo16", "cuckoo12")]
        pairs += [("cuckoo12", b) for b in blooms] + [(b, "cuckoo8") for b in blooms]
        for a, b in pairs:
            if o[a] > o[b] * 1.02:
                viol.append(f"{a}>{b}@{n} ({o[a]:.3f} vs {o[b]:.3f})")
        worst[n] = " ".join(f"{k} {o[k]:.3f}" for k in sorted(o, key=o.get))
    out.append(("H2", "overhead xor < cuckoo16 < cuckoo12 < bloom < cuckoo8 (2%)",
                f"at N3: {worst[N3]}" + (f"; out of order: {'; '.join(viol)}" if viol else ""),
                verdict([not viol])))
    # H3 at N3, 1 thread
    c, txt = [], []
    for f, p in CONFIGS:
        m = [mops("E3", "lookup", f, p, N3, neg, 1) for neg in NEG]
        if None in m:
            c.append(None)
            continue
        if f == "xor":
            x = max(m) / min(m)
            c.append(x <= 1.05)
            txt.append(f"xor{p} max/min {x:.3f}")
        elif f == "cuckoo":
            x = m[0] / m[2]
            c.append(x >= 1.10)
            txt.append(f"cuckoo{p} 0%/90% {x:.3f}")
        else:
            x = m[0] / m[2]
            c.append(x <= 1.05)
            txt.append(f"bloom{p} 0%/90% {x:.3f}")
    out.append(("H3", "N3: xor flat (5%); cuckoo >= 10% slower at 90% neg; bloom not slower",
                "; ".join(txt), verdict(c)))
    # H4
    c, txt = [], []
    for f, p in CONFIGS:
        rs = []
        for neg in NEG:
            a, b = mops("E3", "lookup", f, p, N1, neg, 1), mops("E3", "lookup", f, p, N3, neg, 1)
            rs.append(None if a is None or b is None else a / b)
        c += [None if x is None else x >= 1.5 for x in rs]
        txt.append(f"{f}{p} {'/'.join(r(x) for x in rs)}")
    a, b = mops("E3", "lookup", "bloom", "0.01", N3, 0.5, 1), mops("E3", "lookup", "xor", "8", N3, 0.5, 1)
    bx = None if a is None or b is None else a / b
    c.append(None if bx is None else bx >= 1.2)
    out.append(("H4", "N1/N3 throughput >= 1.5 (each neg share); bloom1% >= 1.2x xor8 at N3 50%",
                "N1/N3 at 0/50/90%: " + "; ".join(txt) + f"; bloom1%/xor8 {r(bx)}", verdict(c)))
    # H5
    c, txt = [], []
    for f, p in CONFIGS:
        p50 = med("E3", "latency", f, p, N3, 0.5, 1, col="p50_ns")
        p99 = med("E3", "latency", f, p, N3, 0.5, 1, col="p99_ns")
        tp99 = med("E3", "latency", f, p, N3, 0.5, 1, col="timer_p99_ns")
        if p50 is None or p99 is None:
            c.append(None)
            continue
        if p50 < tp99:  # R5: below timer resolution, the ratio is not a measurement
            c.append(None)
            txt.append(f"{f}{p} p50 below timer p99")
            continue
        c.append(p99 >= 2 * p50)
        txt.append(f"{f}{p} {p99 / p50:.2f}")
    xa = med("E3", "latency", "xor", "8", N3, 0.5, 1, col="p50_ns")
    xb = med("E3", "latency", "bloom", "0.01", N3, 0.5, 1, col="p50_ns")
    c.append(None if xa is None or xb is None else xa >= xb)
    out.append(("H5", "N3 50%: p99 >= 2 p50 for every filter; xor8 p50 >= bloom1% p50",
                "p99/p50: " + "; ".join(txt) + f"; p50 xor8 {r(xa)} ns, bloom1% {r(xb)} ns", verdict(c)))
    # H6
    c, txt = [], []
    for p in ("8", "12", "16"):
        def band(op, lo, col="ns_per_op"):
            return med("E4", op, "cuckoo", p, SLOTS, 0.0, 1, lo, col)
        i0, i90 = band("insert", 0.0), band("insert", 0.9)
        k50 = band("insert", 0.5, "kicks")
        k90 = band("insert", 0.9, "kicks")
        ops = SLOTS * 0.05
        dels = [band("delete", round(b * 0.05, 2)) for b in range(19)]
        fails = sum(float(rr["failures"]) for (e, op, f, pp, *_), pt in pts.items()
                    if e == "E4" and op == "insert" and pp == p for rr in pt.rows)
        if None in (i0, i90, k50, k90) or None in dels:
            c.append(None)
            continue
        slow = i90 / i0
        kr = math.inf if k50 == 0 and k90 > 0 else (k90 / k50 if k50 else 0.0)
        dv = max(dels) / min(dels)
        c += [slow >= 5, kr >= 10, fails == 0, dv <= 1.25]
        txt.append(f"cuckoo{p}: insert 90-95%/0-5% time {slow:.2f}, evictions/insert {k90 / ops:.3g} vs "
                   f"{k50 / ops:.3g} ({kr:.3g}x), failed inserts {int(fails)}, delete max/min {dv:.3f}")
    out.append(("H6", "insert >= 5x slower at 90-95%; evictions >= 10x 50-55%; no failures; delete within 25%",
                "; ".join(txt), verdict(c)))
    # H7
    c, txt = [], []
    for f, p in CONFIGS:
        m1 = mops("E3", "lookup", f, p, N3, 0.5, 1)
        m4, m8 = mops("E5", "lookup", f, p, N3, 0.5, 4), mops("E5", "lookup", f, p, N3, 0.5, 8)
        if None in (m1, m4, m8):
            c.append(None)
            continue
        c += [2.5 <= m4 / m1 <= 4.0, m8 / m4 >= 1.1]
        txt.append(f"{f}{p} 4t {m4 / m1:.2f}x, 8t/4t {m8 / m4:.2f}")
    out.append(("H7", "N3 50%: 4 threads 2.5-4.0x; 8 threads >= 1.1x 4 threads", "; ".join(txt), verdict(c)))
    # H8
    c, txt = [], []
    for n in (N1, N3):
        b = {f"{f}{p}": med("E6", "build", f, p, n, 0.0, 1) for f, p in CONFIGS}
        if None in b.values():
            c.append(None)
            continue
        bmax = max(v for k, v in b.items() if k.startswith("bloom"))
        xr = min(b["xor8"], b["xor16"]) / bmax
        cr = min(b["cuckoo8"], b["cuckoo12"], b["cuckoo16"]) / bmax
        c += [xr >= 3, cr >= 2]
        txt.append(f"N={n}: xor/bloom >= {xr:.2f}, cuckoo/bloom >= {cr:.2f} (min over configs, vs slowest bloom)")
    retries = sum(float(rr["retries"]) for (e, op, f, *_), pt in pts.items() if op == "build" and f == "xor"
                  for rr in pt.rows)
    c.append(retries == 0)
    out.append(("H8", "xor build >= 3x bloom per key; cuckoo >= 2x; no xor retries",
                "; ".join(txt) + f"; xor retries {int(retries)}", verdict(c)))
    return out


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    raw, outd = argv[1], argv[2]
    os.makedirs(outd, exist_ok=True)
    allrows = read_rows(raw)
    check_mid(allrows)
    rows, r9 = apply_rerun([r for r in allrows if r["stage"] != "build_fix"])
    rows = apply_build_fix(rows + [r for r in allrows if r["stage"] == "build_fix"])
    pts = collect(rows)

    ck = []
    for stage in ("run", "rerun", "build_fix", "mid"):
        sr = [r for r in allrows if r["stage"] == stage]
        if not sr:
            continue
        sp = collect(sr)
        spreads = sorted((max(t for t, _ in p.ns) - min(t for t, _ in p.ns)) / statistics.median(t for t, _ in p.ns)
                         for p in sp.values() if statistics.median(t for t, _ in p.ns) > 0)
        ck.append([stage, len(sr), len(sp), sum(r["migrated"] != "0" for r in sr),
                   sum(r["busy_flag"] == "1" for r in sr), sum(all(f for _, f in p.ns) for p in sp.values()),
                   statistics.median(spreads), sum(x > 0.10 for x in spreads)])
    write(os.path.join(outd, "checks.csv"), ("stage", "rows", "timed_points", "migrated_rows", "flagged_rows",
          "all_flagged_points", "median_spread", "points_spread_over_10pct"), ck)

    if r9 is not None:
        write(os.path.join(outd, "r9_rerun.csv"), ("exp", "op", "filter", "param", "n", "neg_share", "threads",
              "reps_before", "median_before", "reps_after", "median_after", "flagged_after",
              "after_over_before"), r9)

    prow = []
    for k in sorted(pts):
        p = pts[k]
        v = sorted(t for t, _ in p.ns)
        m = statistics.median(v)
        prow.append(list(k) + [len(v), m, (v[-1] - v[0]) / m if m else None, 1e3 / m if m else None,
                               sum(1 for _, x in p.ns if x), p.med(True)])
    write(os.path.join(outd, "points.csv"), KEYF + ("reps", "median_ns_per_op", "spread", "mops",
          "flagged_reps", "median_unflagged"), prow)

    # E2: one space row per configuration and size
    space, e2 = {}, []
    for r in rows:
        if r["op"] != "space":
            continue
        f, p, n = r["filter"], r["param"], int(r["n"])
        if (f, p, n) in space:
            sys.exit(f"process: two space rows for {f} {p} {n}")
        fp, negs, bpe, load = float(r["false_pos"]), float(r["negatives"]), float(r["bits_per_entry"]), \
            float(r["load_lo"])
        mf, mb = model(f, p, n, load)
        lo, hi = wilson(fp, negs)
        fpr = fp / negs
        s = dict(r4=r4_ok(fp, negs, mf), overhead=bpe / math.log2(1 / fpr) if fp > 0 else None)
        space[(f, p, n)] = s
        e2.append([f, p, n, fp, negs, fpr, lo, hi, mf, s["r4"], bpe, mb, float(r["bytes"]) / 1048576,
                   load if f == "cuckoo" else None,
                   s["overhead"], bpe / math.log2(1 / mf), int(float(r["retries"])), int(float(r["failures"]))])
    e2.sort(key=lambda x: (x[0], float(x[1]), x[2]))
    write(os.path.join(outd, "e2_accuracy.csv"), ("filter", "param", "n", "false_pos", "negatives", "fpr",
          "fpr_lo95", "fpr_hi95", "fpr_model", "within_r4", "bits_per_entry", "bpe_model", "table_mib", "load",
          "overhead", "overhead_model_fpr", "retries", "failures"), e2)

    def m(k, col="ns_per_op"):
        return pts[k].med(False, col) if k in pts else None

    e3, e3l, e5, e6 = [], [], [], []
    for f, p in CONFIGS:
        for n in [x for x in (N1, N2, N3) if x != N2 or ("E3", "lookup", f, p, N2, 0.0, 1, 0.0) in pts]:
            for neg in NEG:
                v = m(("E3", "lookup", f, p, n, neg, 1, 0.0))
                e3.append([f, p, n, neg, v, None if not v else 1e3 / v])
                k = ("E3", "latency", f, p, n, neg, 1, 0.0)
                if k in pts:
                    e3l.append([f, p, n, neg] + [m(k, c) for c in ("p50_ns", "p95_ns", "p99_ns", "timer_p50_ns",
                                                                    "timer_p99_ns")])
            k = ("E6", "build", f, p, n, 0.0, 1, 0.0)
            if k in pts:
                e6.append([f, p, n, m(k), m(k, "retries"), m(k, "kicks"), len(pts[k].rows),
                           sum(float(r["failures"]) > 0 for r in pts[k].rows),
                           max(float(r["failures"]) for r in pts[k].rows)])
        base = m(("E3", "lookup", f, p, N3, 0.5, 1, 0.0))
        for t in (1, 2, 4, 8):
            v = base if t == 1 else m(("E5", "lookup", f, p, N3, 0.5, t, 0.0))
            e5.append([f, p, t, v, None if not v else 1e3 / v, None if not v or not base else base / v])
    write(os.path.join(outd, "e3_lookup.csv"), ("filter", "param", "n", "neg_share", "median_ns_per_op", "mops"), e3)
    write(os.path.join(outd, "e3_latency.csv"), ("filter", "param", "n", "neg_share", "p50_ns", "p95_ns", "p99_ns",
          "timer_p50_ns", "timer_p99_ns"), e3l)
    write(os.path.join(outd, "e5_threads.csv"), ("filter", "param", "threads", "median_ns_per_op", "mops",
          "speedup_vs_1t"), e5)
    write(os.path.join(outd, "e6_build.csv"), ("filter", "param", "n", "ns_per_key", "retries", "kicks", "reps",
          "reps_with_refused_inserts", "max_refused_inserts"), e6)

    e4 = []
    for p in ("8", "12", "16"):
        for op in ("insert", "delete"):
            for b in range(19):
                k = ("E4", op, "cuckoo", p, SLOTS, 0.0, 1, round(b * 0.05, 2))
                if k not in pts:
                    continue
                pt = pts[k]
                v = m(k)
                kp = statistics.median(float(r["kicks"]) / float(r["ops"]) for r in pt.rows)
                fl = sum(float(r["failures"]) for r in pt.rows)
                e4.append([p, op, k[7], round(k[7] + 0.05, 2), v, 1e3 / v if v else None, kp, int(fl)])
    write(os.path.join(outd, "e4_insdel.csv"), ("param", "op", "load_lo", "load_hi", "median_ns_per_op", "mops",
          "evictions_per_op", "failures"), e4)

    va, vu = verdicts(pts, space, False), verdicts(pts, space, True)
    vrows = [[h, claim, '"' + meas.replace('"', "'") + '"', v, u, "1" if v != u else "0"]
             for (h, claim, meas, v), (_, _, _, u) in zip(va, vu)]
    write(os.path.join(outd, "verdicts.csv"), ("hypothesis", "claim", "measured", "verdict",
          "verdict_unflagged_only", "load_sensitive"), vrows)


if __name__ == "__main__":
    main(sys.argv)
