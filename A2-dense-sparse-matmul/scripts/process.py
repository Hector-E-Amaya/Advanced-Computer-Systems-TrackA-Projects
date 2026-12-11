#!/usr/bin/env python3
"""process.py RAW_DIR OUT_DIR - turn one A2 measurement run into the
processed tables and the hypothesis verdicts (stdlib only; byte-identical
output for the same input: fixed row order, fixed number formats, LF).

RAW_DIR is data/raw/b2_<time>/ with tune.csv, main.csv and (if stage 3
ran) refine.csv, and, if rerun_flagged.sh ran (gate finding G2-1),
rerun.csv and maybe refine2.csv. A rerun point replaces the original
point, whatever its result; the rerun must cover exactly the points of
main/refine whose repetitions were all busy-flagged. OUT_DIR gets:

  g2_rerun.csv    (only after a rerun) each load-hit point before and after

  points.csv      every point: repetitions, median ns per call (R1), spread,
                  GFLOP/s (executed and useful), flagged repetitions (R7)
  roofs.csv       measured roofs: peak_fma GFLOP/s, bw_read / bw_triad GB/s
  e2_speedup.csv  SIMD-only, threads-only and combined speedups
  e3_breakeven.csv  dense vs sparse per density; d* per series (R6)
  e4_structure.csv  SpMM by structure vs uniform
  e5_workingset.csv GFLOP/s vs square size
  e6_roofline.csv   model intensities (R9), achieved vs roof
  e7_tuning.csv     tile, width and layout candidates
  e8_conversion.csv conversion time, saving per multiply, payback
  checks.csv      run-level checks: rows and points per stage, migrations,
                  repetitions under the minimum time, the largest err/bound,
                  flagged repetitions, spread
  verdicts.csv    H1-H11: measured values, verdict, and whether the verdict
                  changes with unflagged repetitions only (R7)

Rule numbers refer to reports/HYPOTHESES.md.
"""
import csv
import math
import os
import statistics
import sys
from collections import defaultdict

KEYF = ("exp", "kernel", "threads", "m", "k", "n", "density", "structure", "tile")
HEADER = ("exp,kernel,threads,cpus,m,k,n,density,structure,nnz,layout,tile,rep,pos,calls,ticks,"
          "tick_hz,ns,ns_per_call,flops_exec,flops_useful,bytes_probe,gflops,min_time_ok,migrated,"
          "max_other_busy,busy_cpu,busy_flag,max_err_ratio,avail_mib,seed")
SPMM = ("spmm_scalar", "spmm_scalar_cm", "spmm_simd8", "spmm_simd16", "spmm_simd32", "spmm_gather_cm")


def g(x, nd=4):
    """fixed formatting for every number written"""
    if x is None:
        return ""
    if isinstance(x, bool):
        return "1" if x else "0"
    if isinstance(x, int):
        return str(x)
    if x != x or x in (math.inf, -math.inf):
        return "nan"
    return f"{x:.{nd}g}"


def read_rows(raw):
    rows = []
    for stage in ("tune", "main", "refine", "rerun", "refine2"):
        p = os.path.join(raw, stage + ".csv")
        if not os.path.exists(p):
            if stage in ("refine", "rerun", "refine2"):
                continue
            sys.exit(f"process: missing {p}")
        with open(p, newline="") as f:
            first = f.readline().rstrip("\r\n")
            if first != HEADER:
                sys.exit(f"process: {p}: unexpected header")
            f.seek(0)
            for r in csv.DictReader(f):
                r["stage"] = stage
                rows.append(r)
    return rows


class Point:
    def __init__(self, key):
        self.key = key
        self.ns = []        # (ns_per_call, flagged)
        self.first = None   # one row, for constant columns

    def med(self, unflagged=False):
        v = [t for t, fl in self.ns if not (unflagged and fl)]
        if unflagged and len(v) < 3:
            return None
        return statistics.median(v)


def collect(rows):
    pts = {}
    for r in rows:
        if int(r["migrated"]) != 0:
            sys.exit(f"process: migrated row in {r['exp']} {r['kernel']}")
        if not 0.0 <= float(r["max_err_ratio"]) <= 1.0:
            sys.exit(f"process: failed validation in {r['exp']} {r['kernel']}")
        key = tuple(r[k] for k in KEYF)
        p = pts.setdefault(key, Point(key))
        p.ns.append((float(r["ns_per_call"]), r["busy_flag"] == "1"))
        if p.first is None:
            p.first = r
    return pts


def apply_rerun(rows):
    """gate G2-1: rerun points replace the load-hit points of main/refine.
    Returns (rows, g2 table or None); exits if the rerun does not cover
    exactly the points whose repetitions were all busy-flagged."""
    if not any(r["stage"] == "rerun" for r in rows):
        return rows, None
    first = collect([r for r in rows if r["stage"] in ("main", "refine")])
    again = collect([r for r in rows if r["stage"] == "rerun"])
    hit = {k for k, p in first.items() if all(fl for _, fl in p.ns)}
    if set(again) != hit:
        sys.exit("process: rerun.csv does not cover exactly the load-hit points")
    g2 = []
    for key in sorted(hit, key=lambda k: (k[0], k[1], int(k[2]), int(k[3]), int(k[4]), int(k[5]), float(k[6]), k[7], k[8])):
        a, b = first[key], again[key]
        g2.append(list(key) + [len(a.ns), a.med(), len(b.ns), b.med(),
                               sum(1 for _, fl in b.ns if fl), b.med() / a.med()])
    rows = [r for r in rows if not (r["stage"] in ("main", "refine") and tuple(r[k] for k in KEYF) in hit)]
    return rows, g2


class View:
    """median lookups, either over all repetitions or unflagged only (R7)"""

    def __init__(self, pts, unflagged):
        self.pts, self.unflagged = pts, unflagged

    def t(self, exp, kernel, threads, m, k, n, density, structure="uniform", tile=None):
        exps = exp if isinstance(exp, tuple) else (exp,)
        hits = [p for key, p in self.pts.items()
                if key[0] in exps and key[1] == kernel and key[2] == str(threads)
                and key[3] == str(m) and key[4] == str(k) and key[5] == str(n)
                and (density is None or float(key[6]) == density) and key[7] == structure
                and (tile is None or key[8] == tile)]
        if len(hits) != 1:
            return None
        v = hits[0].med(self.unflagged)
        return v if v is not None else hits[0].med(False)

    def p(self, exp, kernel, threads, m, k=0, n=0, density=0.0, structure="-"):
        return self.t(exp, kernel, threads, m, k, n, density, structure)


def write(path, header, rows):
    with open(path, "w", newline="\n") as f:
        f.write(",".join(header) + "\n")
        for r in rows:
            f.write(",".join(g(x) if not isinstance(x, str) else x for x in r) + "\n")


def winners(raw):
    w = {}
    with open(os.path.join(raw, "winners.txt")) as f:
        for line in f:
            k, v = line.split()
            w[k] = v
    return w


def spmm_for(w, n):
    return w["spmm_n64"] if n <= 128 else w["spmm_n512"]


# ---------------- analysis ----------------

def roofs(V):
    r = {}
    for t in (1, 2, 4, 8):
        ns = V.p("E6", "peak_fma", t, 0)
        r[("peak", t)] = None if ns is None else (1 << 20) * 12 * 16 * t / ns
    for t, mib in ((1, 1), (1, 4), (1, 128), (4, 128)):
        ns = V.p("E6", "bw_read", t, mib)
        r[("read", t, mib)] = None if ns is None else mib * 1048576 / ns
    for t in (1, 4):
        ns = V.p("E6", "bw_triad", t, 64)
        r[("triad", t)] = None if ns is None else 3 * 64 * 1048576 / ns
    return r


def e3_series(V, pts):
    """(m, n, threads) -> sorted [(density, T_dense, T_sparse, sparse kernel)]"""
    out = {}
    keys = sorted({(int(k[3]), int(k[5]), int(k[2])) for k in pts if k[0] in ("E3", "E3R")})
    for m, n, t in keys:
        dens = sorted({float(k[6]) for k in pts if k[0] in ("E3", "E3R") and int(k[3]) == m
                       and int(k[5]) == n and int(k[2]) == t})
        rows = []
        for d in dens:
            td = V.t(("E3", "E3R"), "gemm_simd", t, m, m, n, d)
            sk = [k[1] for k in pts if k[0] in ("E3", "E3R") and k[1] in SPMM and int(k[3]) == m
                  and int(k[5]) == n and int(k[2]) == t and float(k[6]) == d]
            ts = V.t(("E3", "E3R"), sk[0], t, m, m, n, d) if len(sk) == 1 else None
            if td is not None and ts is not None:
                rows.append((d, td, ts, sk[0]))
        out[(m, n, t)] = rows
    return out


def crossover(rows):
    """R6: first density where T_s / T_d crosses 1 going up; (d*, lo, hi, n_crossings)"""
    found, n = None, 0
    for (d0, a0, b0, _), (d1, a1, b1, _) in zip(rows, rows[1:]):
        r0, r1 = b0 / a0, b1 / a1
        if (r0 < 1) != (r1 < 1):
            n += 1
            if found is None:
                l0, l1 = math.log(r0), math.log(r1)
                x = math.log(d0) + (0 - l0) * (math.log(d1) - math.log(d0)) / (l1 - l0) if l1 != l0 else math.log(d0)
                found = (math.exp(x), d0, d1)
    if found is None:
        return None, None, None, 0
    return found[0], found[1], found[2], n


def verdicts(V, pts, w, R):
    """list of (id, claim, measured, verdict)"""
    out = []

    def ok(cond):
        return "inconclusive" if cond is None else ("confirmed" if cond else "falsified")

    def rat(a, b):
        return None if a is None or b is None or b == 0 else a / b

    def all_(*c):
        return None if any(x is None for x in c) else all(c)

    # H1
    p1, p4, p8 = R[("peak", 1)], R[("peak", 4)], R[("peak", 8)]
    r1, r4, l2 = R[("read", 1, 128)], R[("read", 4, 128)], R[("read", 1, 1)]
    c = all_(None if p1 is None else 95 <= p1 <= 125, None if p4 is None else p4 >= 3.2 * p1,
             None if p8 is None else p8 <= 1.10 * p4, None if r1 is None else 15 <= r1 <= 23,
             None if r4 is None else 20 <= r4 <= 25.6, None if l2 is None else l2 >= 2 * r1)
    out.append(("H1", "roofs", f"peak 1t {g(p1)} 4t {g(p4)} 8t {g(p8)} GFLOP/s; read DRAM 1t {g(r1)} "
                f"4t {g(r4)} GB/s; L2 1t {g(l2)} GB/s", ok(c)))

    # H2
    tt = {t: V.t("E2_dense", "gemm_tiled", t, 1024, 1024, 1024, 1.0, tile=w["gemm_tiled_tile"]) for t in (1, 2, 4, 8)}
    ts = {t: V.t("E2_dense", "gemm_simd", t, 1024, 1024, 1024, 1.0, tile=w["gemm_simd_tile"]) for t in (1, 2, 4, 8)}
    simd = rat(tt[1], ts[1])
    thr_s, thr_t = rat(ts[1], ts[4]), rat(tt[1], tt[4])
    smt = rat(ts[4], ts[8])
    comb = rat(tt[1], ts[4])
    c = all_(None if simd is None else simd >= 8, None if thr_s is None else 3.0 <= thr_s <= 4.0,
             None if thr_t is None else 3.0 <= thr_t <= 4.0,
             None if smt is None else abs(smt - 1) <= 0.10, None if comb is None else comb >= 25)
    out.append(("H2", "dense SIMD/threads", f"SIMD-only {g(simd)}x; threads 1->4 simd {g(thr_s)}x tiled "
                f"{g(thr_t)}x; 4->8 simd {g(smt)}x; combined {g(comb)}x", ok(c)))

    # H3
    k5 = spmm_for(w, 512)
    parts, conds = [], []
    for d in (0.01, 0.1):
        sc = {t: V.t("E2_sparse", "spmm_scalar", t, 2048, 2048, 512, d) for t in (1, 4, 8)}
        sv = {t: V.t("E2_sparse", k5, t, 2048, 2048, 512, d) for t in (1, 4, 8)}
        s = rat(sc[1], sv[1])
        a, b = rat(sv[1], sv[4]), rat(sc[1], sc[4])
        m = rat(sv[4], sv[8])
        conds += [None if s is None else s >= 3, None if a is None else 2.5 <= a <= 4.0,
                  None if b is None else 2.5 <= b <= 4.0, None if m is None else m < 1.15]
        parts.append(f"d={g(d)}: SIMD {g(s)}x, threads 1->4 simd {g(a)}x scalar {g(b)}x, 4->8 {g(m)}x")
    out.append(("H3", "sparse SIMD/threads", "; ".join(parts), ok(all_(*conds))))

    # H4, H5
    S = e3_series(V, pts)
    ds = {}
    for key, rows in S.items():
        ds[key] = crossover(rows)
    def dstar(m, n, t):
        return ds.get((m, n, t), (None,))[0]
    conds, parts = [], []
    for t in (1, 4):
        a, b = dstar(2048, 512, t), dstar(2048, 64, t)
        conds += [None if a is None else 0.05 <= a <= 0.25, None if a is None or b is None else b > a]
        parts.append(f"{t}t: d*(N=512) {g(a)}, d*(N=64) {g(b)}")
    big = dstar(4096, 512, 4)
    conds.append(None if big is None or dstar(2048, 512, 4) is None else big < dstar(2048, 512, 4))
    lows = []
    for key, rows in S.items():
        r = [x for x in rows if x[0] == 0.001]
        if r:
            lows.append(r[0][1] / r[0][2])
            conds.append(r[0][1] / r[0][2] >= 10)
    parts.append(f"4096: d* {g(big)}; dense/sparse at 0.1%: min {g(min(lows) if lows else None)}x")
    out.append(("H4", "break-even density", "; ".join(parts), ok(all_(*conds) if conds else None)))
    worst = None
    for key, rows in S.items():
        grid = [x[1] for x in rows if any(abs(x[0] - d) < 1e-12 for d in (0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0))]
        if grid:
            v = max(grid) / min(grid)
            worst = v if worst is None else max(worst, v)
    out.append(("H5", "dense ignores density", f"largest max/min of gemm_simd medians over the grid {g(worst)}",
                ok(None if worst is None else worst <= 1.10)))

    # H6
    conds, parts = [], []
    for d in (0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0):
        u = V.t(("E3",), k5, 4, 2048, 2048, 512, d)
        b = V.t("E4", k5, 4, 2048, 2048, 512, d, "banded")
        p = V.t("E4", k5, 4, 2048, 2048, 512, d, "powerlaw")
        rb, rp = rat(u, b), rat(u, p)
        if d >= 0.01:
            conds.append(None if rb is None else rb >= 1.2)
        conds.append(None if rp is None else rp >= 0.85)
        parts.append(f"{g(d)}: banded {g(rb)}x powerlaw {g(rp)}x")
    out.append(("H6", "structure (speed vs uniform)", "; ".join(parts), ok(all_(*conds))))

    # H7
    gs = {n: V.t("E5", "gemm_simd", 1, n, n, n, 1.0, tile=w["gemm_simd_tile"]) for n in (256, 512, 1024, 2048, 4096)}
    gf = {n: (None if v is None else 2 * n ** 3 / v) for n, v in gs.items()}
    rng = None if any(v is None for v in gf.values()) else min(gf.values()) / max(gf.values())
    nv = rat(V.t("E5", "gemm_naive", 1, 1024, 1024, 1024, 1.0), V.t("E5", "gemm_naive", 1, 256, 256, 256, 1.0))
    nv = None if nv is None else nv / 64.0  # time ratio / work ratio = GFLOP/s(256) / GFLOP/s(1024)
    sp = {n: V.t("E5", spmm_for(w, n), 1, n, n, n, 0.01) for n in (512, 4096)}
    spf = None
    if None not in sp.values():
        f = {}
        for n in sp:
            key = [k for k in pts if k[0] == "E5" and k[1] == spmm_for(w, n) and k[2] == "1"
                   and int(k[3]) == n]
            f[n] = float(pts[key[0]].first["flops_useful"]) / sp[n]
        spf = f[512] / f[4096]
    c = all_(None if rng is None else rng >= 0.75, None if nv is None else nv >= 2,
             None if spf is None else spf >= 1.5)
    out.append(("H7", "working set", f"gemm_simd 1t min/max GFLOP/s n=256..4096 {g(rng)}; naive "
                f"GFLOP/s 256 / 1024 {g(nv)}; SpMM 1% GFLOP/s 512 / 4096 {g(spf)}", ok(c)))

    # H8
    conds, parts = [], []
    for t in (1, 4):
        pk, bw = R[("peak", t)], R[("read", t, 128)]
        for exp, n in (("E2_dense", 1024), ("E5", 1024), ("E5", 2048), ("E5", 4096)):
            ns = V.t(exp, "gemm_simd", t, n, n, n, 1.0, tile=w["gemm_simd_tile"])
            if ns is None or pk is None or bw is None:
                conds.append(None)
                continue
            eff = 2 * n ** 3 / ns / pk
            ai = 2 * n ** 3 / (4 * 4 * n * n)
            conds += [eff >= 0.6, ai > pk / bw]
            parts.append(f"dense {exp} n={n} {t}t: {g(eff)} of peak")
        for d in (0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1):
            ns = V.t("E3", k5, t, 2048, 2048, 512, d)
            key = [k for k in pts if k[0] == "E3" and k[1] == k5 and k[2] == str(t) and k[3] == "2048"
                   and k[5] == "512" and float(k[6]) == d]
            if ns is None or not key or pk is None:
                conds.append(None)
                continue
            fl = float(pts[key[0]].first["flops_useful"]) / ns
            conds.append(fl / pk <= 0.25)
            if t == 1 and R[("read", 1, 4)] is not None:
                q = fl / (0.5 * R[("read", 1, 4)])
                conds.append(0.5 <= q <= 1.5)
                parts.append(f"SpMM {g(d)} 1t: {g(fl / pk)} of peak, {g(q)}x no-reuse L3 model")
    out.append(("H8", "roofline placement", "; ".join(parts), ok(all_(*conds) if conds else None)))

    # H9, H10
    conds, parts = [], []
    for n in (64, 512):
        a = V.t("E7_layout", "spmm_scalar", 1, 2048, 2048, n, 0.01)
        b = V.t("E7_layout", "spmm_scalar_cm", 1, 2048, 2048, n, 0.01)
        c_ = V.t("E7_layout", "spmm_gather_cm", 1, 2048, 2048, n, 0.01)
        rb, rc = rat(b, a), rat(c_, a)
        gv = rat(b, c_)
        conds += [None if rb is None else rb > 1.05, None if rc is None else rc > 1.05,
                  None if gv is None else gv <= 1.05]
        parts.append(f"N={n}: scalar_cm {g(rb)}x, gather {g(rc)}x the row-major time; scalar_cm/gather {g(gv)}")
    out.append(("H9", "layout", "; ".join(parts), ok(all_(*conds))))
    w5 = {k: V.t("E7_spmm_width", k, 1, 2048, 2048, 512, 0.01) for k in ("spmm_simd8", "spmm_simd16", "spmm_simd32")}
    w6 = {k: V.t("E7_spmm_width", k, 1, 2048, 2048, 64, 0.01) for k in w5}
    a = rat(w5["spmm_simd8"], w5["spmm_simd32"])
    b = None if None in w6.values() else max(w6.values()) / min(w6.values())
    out.append(("H10", "SpMM width", f"N=512: width 8 / width 32 time {g(a)}; N=64: max/min of widths {g(b)}",
                ok(all_(None if a is None else a >= 1.10, None if b is None else b <= 1.10))))

    # H11
    cl, ch = V.t("E8", "convert", 1, 2048, 2048, 64, 0.001), V.t("E8", "convert", 1, 2048, 2048, 64, 0.1)
    flat = rat(cl, ch)
    conds = [None if flat is None else abs(flat - 1) <= 0.25]
    parts = [f"conversion 0.1% / 10% {g(flat)}"]
    dst = dstar(2048, 64, 1)
    for row in S.get((2048, 64, 1), []):
        d, td, tsp, _ = row
        if d not in (0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0):
            continue
        tc = V.t("E8", "convert", 1, 2048, 2048, 64, d)
        if tc is None:
            continue
        save = td - tsp
        pay = tc / save if save > 0 else None
        if d <= 0.01:
            conds.append(pay is not None and pay <= 1)
        if dst is not None and d > dst:
            conds.append(pay is None)
        parts.append(f"{g(d)}: payback {g(pay) if pay is not None else 'never'}")
    out.append(("H11", "conversion", "; ".join(parts), ok(all_(*conds))))
    return out, S, ds


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    raw, outd = argv[1], argv[2]
    os.makedirs(outd, exist_ok=True)
    rows = read_rows(raw)
    allrows = rows
    rows, g2 = apply_rerun(rows)
    pts = collect(rows)
    w = winners(raw)
    V, U = View(pts, False), View(pts, True)
    R = roofs(V)

    ck = []
    for stage in ("tune", "main", "refine", "rerun", "refine2"):
        sr = [r for r in allrows if r["stage"] == stage]
        if not sr:
            continue
        sp = collect(sr)
        spreads = sorted((max(t for t, _ in p.ns) - min(t for t, _ in p.ns)) / p.med() for p in sp.values())
        ck.append([stage, len(sr), len(sp), sum(r["migrated"] != "0" for r in sr),
                   sum(r["min_time_ok"] != "1" for r in sr), max(float(r["max_err_ratio"]) for r in sr),
                   sum(r["busy_flag"] == "1" for r in sr), sum(all(f for _, f in p.ns) for p in sp.values()),
                   statistics.median(spreads), sum(x > 0.10 for x in spreads)])
    write(os.path.join(outd, "checks.csv"), ("stage", "rows", "points", "migrated_rows", "rows_under_min_time",
          "max_err_over_bound", "flagged_rows", "all_flagged_points", "median_spread", "points_spread_over_10pct"), ck)

    if g2 is not None:
        write(os.path.join(outd, "g2_rerun.csv"), KEYF + ("reps_before", "median_before", "reps_after",
              "median_after", "flagged_after", "after_over_before"), g2)

    # points.csv
    prow = []
    for key in sorted(pts, key=lambda k: (k[0], k[1], int(k[2]), int(k[3]), int(k[4]), int(k[5]), float(k[6]), k[7], k[8])):
        p = pts[key]
        v = sorted(t for t, _ in p.ns)
        med = statistics.median(v)
        nfl = sum(1 for _, fl in p.ns if fl)
        um = p.med(True)
        fe, fu = float(p.first["flops_exec"]), float(p.first["flops_useful"])
        prow.append(list(key) + [p.first["nnz"], p.first["layout"], len(v), med, (v[-1] - v[0]) / med,
                                 fe / med if fe else None, fu / med if fu else None, nfl, um])
    write(os.path.join(outd, "points.csv"), KEYF + ("nnz", "layout", "reps", "median_ns_per_call", "spread",
          "gflops_exec", "gflops_useful", "flagged_reps", "median_unflagged"), prow)

    write(os.path.join(outd, "roofs.csv"), ("roof", "threads", "size_mib", "value", "unit"),
          [["peak_fma", t, "", R[("peak", t)], "GFLOP/s"] for t in (1, 2, 4, 8)] +
          [["bw_read", t, mib, R[("read", t, mib)], "GB/s"] for t, mib in ((1, 1), (1, 4), (1, 128), (4, 128))] +
          [["bw_triad", t, 192, R[("triad", t)], "GB/s"] for t in (1, 4)])

    vs, S, ds = verdicts(V, pts, w, R)
    vu, _, _ = verdicts(U, pts, w, roofs(U))

    # e2
    e2 = []
    tt1 = V.t("E2_dense", "gemm_tiled", 1, 1024, 1024, 1024, 1.0, tile=w["gemm_tiled_tile"])
    for k, tile in (("gemm_tiled", w["gemm_tiled_tile"]), ("gemm_simd", w["gemm_simd_tile"])):
        for t in (1, 2, 4, 8):
            ns = V.t("E2_dense", k, t, 1024, 1024, 1024, 1.0, tile=tile)
            e2.append(["dense", k, t, 1.0, ns, None if ns is None else 2 * 1024 ** 3 / ns,
                       None if ns is None or tt1 is None else tt1 / ns])
    for d in (0.01, 0.1):
        base = V.t("E2_sparse", "spmm_scalar", 1, 2048, 2048, 512, d)
        for k in ("spmm_scalar", spmm_for(w, 512)):
            for t in (1, 2, 4, 8):
                ns = V.t("E2_sparse", k, t, 2048, 2048, 512, d)
                key = [x for x in pts if x[0] == "E2_sparse" and x[1] == k and x[2] == str(t) and float(x[6]) == d]
                fu = float(pts[key[0]].first["flops_useful"]) if key else None
                e2.append(["sparse", k, t, d, ns, None if ns is None or fu is None else fu / ns,
                           None if ns is None or base is None else base / ns])
    write(os.path.join(outd, "e2_speedup.csv"), ("family", "kernel", "threads", "density", "median_ns",
          "gflops_useful", "speedup_vs_scalar_1t"), e2)

    # e3
    e3 = []
    for (m, n, t), rows3 in sorted(S.items()):
        dst, lo, hi, nc = ds[(m, n, t)]
        for d, td, tsp, k in rows3:
            e3.append([m, n, t, d, k, td, tsp, tsp / td, dst, lo, hi, nc])
    write(os.path.join(outd, "e3_breakeven.csv"), ("m", "n", "threads", "density", "sparse_kernel", "dense_ns",
          "sparse_ns", "sparse_over_dense", "d_star", "d_lo", "d_hi", "crossings"), e3)

    # e4
    k5 = spmm_for(w, 512)
    e4 = []
    for st in ("uniform", "banded", "powerlaw"):
        for d in (0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0):
            ns = V.t("E3" if st == "uniform" else "E4", k5, 4, 2048, 2048, 512, d, st)
            u = V.t("E3", k5, 4, 2048, 2048, 512, d)
            e4.append([st, d, ns, None if ns is None or u is None else u / ns])
    write(os.path.join(outd, "e4_structure.csv"), ("structure", "density", "median_ns", "speed_vs_uniform"), e4)

    # e5
    e5 = []
    for key in sorted(k for k in pts if k[0] == "E5"):
        p = pts[key]
        med = p.med()
        fu = float(p.first["flops_useful"])
        n = int(key[3])
        e5.append([key[1], int(key[2]), n, 4 * 3 * n * n / 1048576, med, fu / med])
    e5.sort(key=lambda r: (r[0], r[1], r[2]))
    write(os.path.join(outd, "e5_workingset.csv"), ("kernel", "threads", "n", "dense_footprint_mib", "median_ns",
          "gflops_useful"), e5)

    # e6: model intensities (R9) and roofs, for threads with measured roofs
    e6 = []
    for key in sorted(pts, key=lambda k: (k[0], k[1], int(k[2]), int(k[3]), int(k[5]), float(k[6]), k[7])):
        exp, kern, t = key[0], key[1], int(key[2])
        if exp not in ("E2_dense", "E2_sparse", "E3", "E3R", "E5") or t not in (1, 4):
            continue
        p = pts[key]
        m, k, n = int(key[3]), int(key[4]), int(key[5])
        nnz = int(p.first["nnz"])
        med = p.med()
        fe, fu = float(p.first["flops_exec"]), float(p.first["flops_useful"])
        if kern in SPMM:
            comp = nnz * 8 + (m + 1) * 8 + 4 * k * n + 8 * m * n
            nore = nnz * (8 + 4 * n) + 8 * m * n
            ai_c, ai_n = fe / comp, fe / nore
        else:
            comp = 4 * (m * k + k * n + 2 * m * n)
            ai_c, ai_n = fe / comp, None
        pk, bw = R[("peak", t)], R[("read", t, 128)]
        roof = None if pk is None or bw is None else min(pk, ai_c * bw)
        e6.append([exp, kern, t, m, k, n, float(key[6]), key[7], ai_c, ai_n, fe / med, fu / med, pk, bw, roof,
                   None if roof is None else fe / med / roof])
    write(os.path.join(outd, "e6_roofline.csv"), ("exp", "kernel", "threads", "m", "k", "n", "density",
          "structure", "ai_compulsory_model", "ai_noreuse_model", "gflops_exec", "gflops_useful",
          "peak_gflops", "dram_read_gbs", "roof_compulsory_gflops", "fraction_of_roof"), e6)

    # e7
    e7 = []
    for key in sorted(k for k in pts if k[0].startswith("E7")):
        p = pts[key]
        e7.append([key[0], key[1], int(key[5]), key[8], p.med(), (lambda v: (v[-1] - v[0]) / statistics.median(v))(sorted(t for t, _ in p.ns))])
    write(os.path.join(outd, "e7_tuning.csv"), ("exp", "kernel", "n", "tile", "median_ns", "spread"), e7)
    with open(os.path.join(outd, "winners.txt"), "w", newline="\n") as f:
        for k in sorted(w):
            f.write(f"{k} {w[k]}\n")

    # e8
    e8 = []
    for m, n in ((2048, 64), (4096, 512)):
        for d in (0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0):
            tc = V.t("E8", "convert", 1, m, m, n, d)
            for t in ((1, 4) if m == 2048 else (4,)):
                row = [x for x in S.get((m, n, t), []) if x[0] == d]
                if not row:
                    continue
                _, td, tsp, _ = row[0]
                save = td - tsp
                e8.append([m, n, t, d, tc, td, tsp, save, tc / save if save > 0 and tc is not None else None])
    write(os.path.join(outd, "e8_conversion.csv"), ("m", "n", "multiply_threads", "density", "convert_ns",
          "dense_ns", "sparse_ns", "saving_ns", "multiplies_to_pay_back"), e8)

    vrows = []
    for (h, claim, meas, verdict), (_, _, measu, verdu) in zip(vs, vu):
        vrows.append([h, claim, '"' + meas.replace('"', "'") + '"', verdict, verdu,
                      "1" if verdict != verdu else "0"])
    write(os.path.join(outd, "verdicts.csv"), ("hypothesis", "claim", "measured", "verdict",
          "verdict_unflagged_only", "load_sensitive"), vrows)


if __name__ == "__main__":
    main(sys.argv)
