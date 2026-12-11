#!/usr/bin/env python3
"""make_plans.py - generate the A2 measurement plans (stdlib only, deterministic).

The sweep runs in three stages, and the rules that connect them are fixed
here, before any data (HYPOTHESES.md, rules R4 and R5):

  python3 make_plans.py tune OUT.plan
      Stage 1, E7: tile and width tuning, layout comparison.
  python3 make_plans.py main TUNE.csv OUT.plan WINNERS.txt
      Stage 2, E2-E6, E8, using the tuning winners (R4): the tile or width
      with the lowest median ns per call wins; ties go to the earlier
      candidate in the list below.
  python3 make_plans.py refine MAIN.csv OUT.plan
      Stage 3: crossover refinement (R5). For each E3 series (size, N,
      threads), the densities are walked upward; where the sign of
      median(sparse) - median(dense) changes between two adjacent grid
      densities, 5 log-spaced densities strictly between them are added,
      for both kernels. No sign change, no refinement. An empty plan is
      written as a comment only.

The medians use every repetition of a point (including spread-rule
reruns), as the analysis does.

Added at the Batch 2 correction gate (AI-USE.md, gate finding G2-1), after
the main run and before any analysis was written:

  python3 make_plans.py rerun RAW_DIR OUT.plan
      The load-hit points: every point of main.csv and refine.csv whose
      repetitions are ALL busy-flagged (rule R7). Their plan lines are
      copied unchanged, in plan order, so the rerun measures the same
      inputs (same seed, same shapes) with the same code.
  python3 make_plans.py refine2 RAW_DIR OUT.plan
      After the rerun: rule R5 again, on main.csv with the rerun points
      replacing the originals; OUT.plan gets only the refinement lines
      that refine.plan does not already have (none: a comment only).
"""
import csv
import os
import statistics
import sys
from collections import defaultdict

DENSITIES = [0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0]
GEMM_TILES = ["96:1024:256", "48:1024:256", "192:1024:256", "96:1024:128", "96:1024:512",
              "96:4096:256"]
TILED_TILES = ["32:256:64", "16:128:32", "64:512:128", "8:1024:256"]
WIDTHS = ["spmm_simd8", "spmm_simd16", "spmm_simd32"]
TUNE_N = [64, 512]


def fmt(d):
    return f"{d:.6g}"


def tune_plan():
    lines = ["# Stage 1 (E7): tuning and layout, 1 thread"]
    for t in GEMM_TILES:
        lines.append(f"E7_gemm_tile gemm_simd 1 1024 1024 1024 1 uniform {t}")
    for t in TILED_TILES:
        lines.append(f"E7_tiled_tile gemm_tiled 1 512 512 512 1 uniform {t}")
    for n in TUNE_N:
        for w in WIDTHS:
            lines.append(f"E7_spmm_width {w} 1 2048 2048 {n} 0.01 uniform")
        for k in ["spmm_scalar", "spmm_scalar_cm", "spmm_gather_cm"]:
            lines.append(f"E7_layout {k} 1 2048 2048 {n} 0.01 uniform")
    return lines


def row_key(r):
    return (r["exp"], r["kernel"], int(r["threads"]), int(r["m"]), int(r["k"]), int(r["n"]),
            float(r["density"]), r["structure"], r["tile"])


def plan_key(line):
    """plan line -> the key a2bench writes for it ('-' fields of the probes are written as 0)"""
    f = line.split()
    num = lambda x, t: t(0) if x == "-" else t(x)
    return (f[0], f[1], int(f[2]), num(f[3], int), num(f[4], int), num(f[5], int),
            num(f[6], float), f[7], f[8] if len(f) > 8 else "-")


def reps(path):
    """key -> [(ns_per_call, busy_flag)] over every repetition"""
    acc = defaultdict(list)
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            acc[row_key(r)].append((float(r["ns_per_call"]), r["busy_flag"] == "1"))
    return acc


def medians(path, replace=None):
    """(exp, kernel, threads, m, k, n, density, structure, tile) -> median ns_per_call;
    points present in the CSV 'replace' take its repetitions instead"""
    acc = reps(path)
    if replace:
        for k, v in reps(replace).items():
            if k not in acc:
                sys.exit(f"make_plans: rerun point {k} is not in {path}")
            acc[k] = v
    return {k: statistics.median(t for t, _ in v) for k, v in acc.items()}


def load_hit(path):
    return {k for k, v in reps(path).items() if all(fl for _, fl in v)}


def rerun_plan(raw):
    L = ["# Gate G2-1 rerun: points of main/refine with every repetition busy-flagged"]
    for stage in ("main", "refine"):
        csvp, planp = f"{raw}/{stage}.csv", f"{raw}/{stage}.plan"
        if not os.path.exists(csvp):
            continue
        hit = load_hit(csvp)
        with open(planp) as f:
            lines = [ln.strip() for ln in f if ln.strip() and not ln.startswith("#")]
        found = set()
        for ln in lines:
            if plan_key(ln) in hit:
                L.append(ln)
                found.add(plan_key(ln))
        if found != hit:
            sys.exit(f"make_plans: {stage}: load-hit points missing from the plan: {sorted(hit - found)}")
    return L


def pick(med, cands, match):
    """lowest median among candidates; ties -> earlier candidate"""
    best, best_t = None, None
    for c in cands:
        ts = [t for k, t in med.items() if match(k, c)]
        if len(ts) != 1:
            sys.exit(f"make_plans: expected one tuning point for {c}, found {len(ts)}")
        if best_t is None or ts[0] < best_t:
            best, best_t = c, ts[0]
    return best


def winners(tune_csv):
    med = medians(tune_csv)
    w = {
        "gemm_simd_tile": pick(med, GEMM_TILES, lambda k, c: k[0] == "E7_gemm_tile" and k[8] == c),
        "gemm_tiled_tile": pick(med, TILED_TILES, lambda k, c: k[0] == "E7_tiled_tile" and k[8] == c),
    }
    for n in TUNE_N:
        w[f"spmm_n{n}"] = pick(med, WIDTHS,
                               lambda k, c, n=n: k[0] == "E7_spmm_width" and k[1] == c and k[5] == n)
    return w


def spmm_for(w, n):
    """R4: N <= 128 uses the N = 64 winner, larger N the N = 512 winner"""
    return w["spmm_n64"] if n <= 128 else w["spmm_n512"]


def main_plan(w):
    ts, tt = w["gemm_simd_tile"], w["gemm_tiled_tile"]
    L = ["# Stage 2: E2-E6, E8 with the stage-1 winners " +
         ", ".join(f"{k}={v}" for k, v in sorted(w.items()))]
    # E2: SIMD-only, threads-only, both (1, 2, 4 = physical cores, 8 = SMT)
    for t in (1, 2, 4, 8):
        L.append(f"E2_dense gemm_tiled {t} 1024 1024 1024 1 uniform {tt}")
        L.append(f"E2_dense gemm_simd {t} 1024 1024 1024 1 uniform {ts}")
        for d in (0.01, 0.1):
            L.append(f"E2_sparse spmm_scalar {t} 2048 2048 512 {fmt(d)} uniform")
            L.append(f"E2_sparse {spmm_for(w, 512)} {t} 2048 2048 512 {fmt(d)} uniform")
    # E3: density break-even, 2048 at N = 64 and 512 with 1 and 4 threads;
    # 4096 at N = 512 with 4 threads. E8: conversion in the same groups.
    for n in (64, 512):
        for t in (1, 4):
            for d in DENSITIES:
                L.append(f"E3 gemm_simd {t} 2048 2048 {n} {fmt(d)} uniform {ts}")
                L.append(f"E3 {spmm_for(w, n)} {t} 2048 2048 {n} {fmt(d)} uniform")
    for d in DENSITIES:
        L.append(f"E8 convert 1 2048 2048 64 {fmt(d)} uniform")
        L.append(f"E3 gemm_simd 4 4096 4096 512 {fmt(d)} uniform {ts}")
        L.append(f"E3 {spmm_for(w, 512)} 4 4096 4096 512 {fmt(d)} uniform")
        L.append(f"E8 convert 1 4096 4096 512 {fmt(d)} uniform")
    # E4: structure, 2048, N = 512, 4 threads (dense time does not depend on
    # the pattern; its reference is the E3 uniform series)
    for st in ("banded", "powerlaw"):
        for d in DENSITIES:
            L.append(f"E4 {spmm_for(w, 512)} 4 2048 2048 512 {fmt(d)} {st}")
    # E5: working set, square n, 1 and 4 threads; naive only up to 1024
    for n in (64, 128, 256, 512, 1024, 2048, 4096):
        for t in (1, 4):
            L.append(f"E5 gemm_simd {t} {n} {n} {n} 1 uniform {ts}")
            L.append(f"E5 {spmm_for(w, n)} {t} {n} {n} {n} 0.01 uniform")
        if n <= 1024:
            L.append(f"E5 gemm_naive 1 {n} {n} {n} 1 uniform")
    # E6: roofs. peak FMA; read bandwidth from L2 (1 MiB), L3 (4 MiB) and
    # DRAM (128 MiB); triad from DRAM (3 x 64 MiB)
    for t in (1, 2, 4, 8):
        L.append(f"E6 peak_fma {t} - - - - -")
    L.append("E6 bw_read 1 1 - - - -")
    L.append("E6 bw_read 1 4 - - - -")
    for t in (1, 4):
        L.append(f"E6 bw_read {t} 128 - - - -")
        L.append(f"E6 bw_triad {t} 64 - - - -")
    return L


def refine_plan(main_csv, replace=None):
    med = medians(main_csv, replace)
    series = defaultdict(dict)  # (m, n, threads) -> density -> {dense, sparse}
    tiles = {}
    for (exp, kern, t, m, k, n, d, st, tile), v in med.items():
        if exp != "E3":
            continue
        role = "dense" if kern == "gemm_simd" else "sparse"
        series[(m, n, t)].setdefault(d, {})[role] = (kern, v)
        if role == "dense":
            tiles[(m, n, t)] = tile
    L = ["# Stage 3: crossover refinement (rule R5)"]
    for key in sorted(series):
        m, n, t = key
        pts = sorted(series[key].items())
        for (d0, a), (d1, b) in zip(pts, pts[1:]):
            if not ({"dense", "sparse"} <= a.keys() and {"dense", "sparse"} <= b.keys()):
                continue
            s0 = a["sparse"][1] - a["dense"][1]
            s1 = b["sparse"][1] - b["dense"][1]
            if (s0 < 0) == (s1 < 0):
                continue
            L.append(f"# m={m} n={n} threads={t}: sign change between {fmt(d0)} and {fmt(d1)}")
            for i in range(1, 6):
                d = d0 * (d1 / d0) ** (i / 6)
                L.append(f"E3R gemm_simd {t} {m} {m} {n} {fmt(d)} uniform {tiles[key]}")
                L.append(f"E3R {a['sparse'][0]} {t} {m} {m} {n} {fmt(d)} uniform")
    return L


def write(path, lines):
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def main(argv):
    if len(argv) == 3 and argv[1] == "tune":
        write(argv[2], tune_plan())
    elif len(argv) == 5 and argv[1] == "main":
        w = winners(argv[2])
        write(argv[3], main_plan(w))
        write(argv[4], [f"{k} {v}" for k, v in sorted(w.items())])
    elif len(argv) == 4 and argv[1] == "refine":
        write(argv[3], refine_plan(argv[2]))
    elif len(argv) == 4 and argv[1] == "rerun":
        write(argv[3], rerun_plan(argv[2]))
    elif len(argv) == 4 and argv[1] == "refine2":
        raw = argv[2]
        with open(f"{raw}/refine.plan") as f:
            have = {ln.strip() for ln in f if not ln.startswith("#")}
        new = refine_plan(f"{raw}/main.csv", f"{raw}/rerun.csv")
        L = ["# Gate G2-1: refinement lines added by the rerun (rule R5 on the merged medians)"]
        L += [ln for ln in new if not ln.startswith("#") and ln not in have]
        write(argv[3], L)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv)
