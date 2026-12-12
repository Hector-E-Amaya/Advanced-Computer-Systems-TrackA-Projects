#!/usr/bin/env python3
"""test_make_plans.py - the stage rules of scripts/make_plans.py (R4, R5) on
synthetic CSVs whose answers are known. stdlib only. Prints PASS/FAIL lines
and "test_make_plans: P/T passed"; exit 1 on any failure."""
import csv
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MP = os.path.join(HERE, "..", "scripts", "make_plans.py")
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
import make_plans as mp  # noqa: E402

FIELDS = ["exp", "kernel", "threads", "m", "k", "n", "density", "structure", "tile", "ns_per_call", "busy_flag"]
results = []


def check(ok, name):
    results.append(ok)
    print(("PASS " if ok else "FAIL ") + name)


def write_csv(path, rows):
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        for r in rows:
            w.writerow(r)


def row(exp, kern, t, m, k, n, d, tile, ns, st="uniform", fl=0):
    return dict(exp=exp, kernel=kern, threads=t, m=m, k=k, n=n, density=d, structure=st, tile=tile,
                ns_per_call=ns, busy_flag=fl)


def parse_plan(path):
    out = []
    with open(path) as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                out.append(line.split())
    return out


def main():
    tmp = tempfile.mkdtemp()
    # tune plan: 22 points, valid fields
    tp = os.path.join(tmp, "tune.plan")
    subprocess.run([sys.executable, MP, "tune", tp], check=True)
    pts = parse_plan(tp)
    check(len(pts) == 22 and all(len(p) in (8, 9) for p in pts), f"tune plan: 22 points ({len(pts)})")

    # winners: lowest median; repeated reps use the median; ties -> earlier
    rows = []
    for i, t in enumerate(mp.GEMM_TILES):
        ns = [100, 100, 100] if i != 2 else [50, 500, 60]  # 192:... median 60 wins
        rows += [row("E7_gemm_tile", "gemm_simd", 1, 1024, 1024, 1024, 1, t, v) for v in ns]
    for i, t in enumerate(mp.TILED_TILES):
        rows.append(row("E7_tiled_tile", "gemm_tiled", 1, 512, 512, 512, 1, t, 70 if i in (1, 3) else 90))
    for n, best in ((64, "spmm_simd8"), (512, "spmm_simd32")):
        for w in mp.WIDTHS:
            rows.append(row("E7_spmm_width", w, 1, 2048, 2048, n, 0.01, "-", 10 if w == best else 20))
    tc = os.path.join(tmp, "tune.csv")
    write_csv(tc, rows)
    w = mp.winners(tc)
    check(w == {"gemm_simd_tile": "192:1024:256", "gemm_tiled_tile": "16:128:32",
                "spmm_n64": "spmm_simd8", "spmm_n512": "spmm_simd32"},
          f"R4 winners: median, tie to the earlier candidate, per N ({w})")

    mpl = os.path.join(tmp, "main.plan")
    subprocess.run([sys.executable, MP, "main", tc, mpl, os.path.join(tmp, "win.txt")], check=True)
    pts = parse_plan(mpl)
    e3 = [p for p in pts if p[0] == "E3"]
    ok = all(p[8] == "192:1024:256" for p in e3 if p[1] == "gemm_simd")
    ok &= all(p[1] == ("spmm_simd8" if int(p[5]) <= 128 else "spmm_simd32") for p in e3 if p[1] != "gemm_simd")
    ok &= {p[6] for p in e3} == {mp.fmt(d) for d in mp.DENSITIES} and "1" in {p[6] for p in e3}
    ok &= all(int(p[2]) <= 4 for p in pts if p[0] not in ("E2_dense", "E2_sparse", "E6"))
    check(ok and len(pts) == 207, f"main plan: winners applied, density grid to 100%, 8 threads only in E2/E6 ({len(pts)} points)")

    # refinement: one series with a sign change between 0.05 and 0.1, one without
    rows = []
    for d in mp.DENSITIES:
        rows.append(row("E3", "gemm_simd", 1, 2048, 2048, 64, d, "96:1024:256", 100))
        rows.append(row("E3", "spmm_simd16", 1, 2048, 2048, 64, d, "-", 1000 * d))  # crosses at 0.1
        rows.append(row("E3", "gemm_simd", 4, 2048, 2048, 64, d, "96:1024:256", 100))
        rows.append(row("E3", "spmm_simd16", 4, 2048, 2048, 64, d, "-", 1 + 10 * d))  # never crosses
    rows.append(row("E2_sparse", "spmm_scalar", 1, 2048, 2048, 64, 0.5, "-", 1))  # other exps ignored
    mc = os.path.join(tmp, "main.csv")
    write_csv(mc, rows)
    rp = os.path.join(tmp, "refine.plan")
    subprocess.run([sys.executable, MP, "refine", mc, rp], check=True)
    pts = parse_plan(rp)
    ds = sorted({float(p[6]) for p in pts})
    ok = len(pts) == 10 and len(ds) == 5 and all(0.05 < d < 0.1 for d in ds)
    ok &= all(p[2] == "1" and p[0] == "E3R" for p in pts)
    ok &= {p[1] for p in pts} == {"gemm_simd", "spmm_simd16"}
    ok &= all(p[8] == "96:1024:256" for p in pts if p[1] == "gemm_simd")
    check(ok, f"R5 refinement: 5 densities strictly inside the one bracket, both kernels, only the crossing series ({len(pts)} points, {ds})")

    # no sign change anywhere -> no points
    rows = [r for r in rows if r["threads"] == 4]
    write_csv(mc, rows)
    subprocess.run([sys.executable, MP, "refine", mc, rp], check=True)
    check(parse_plan(rp) == [], "R5: no sign change, no refinement points")

    # gate G2-1 rerun plan: exactly the all-flagged points, plan lines unchanged, in plan order
    raw = os.path.join(tmp, "raw")
    os.mkdir(raw)
    with open(os.path.join(raw, "main.plan"), "w") as f:
        f.write("# c\nE3 gemm_simd 1 2048 2048 64 0.1 uniform 96:1024:256\nE3 spmm_simd16 1 2048 2048 64 0.1 uniform\n"
                "E6 peak_fma 4 - - - - -\nE6 bw_read 1 128 - - - -\n")
    write_csv(os.path.join(raw, "main.csv"), [
        row("E3", "gemm_simd", 1, 2048, 2048, 64, 0.1, "96:1024:256", 5, fl=1),
        row("E3", "gemm_simd", 1, 2048, 2048, 64, 0.1, "96:1024:256", 5, fl=0),   # partly flagged
        row("E3", "spmm_simd16", 1, 2048, 2048, 64, 0.1, "-", 5, fl=1),
        row("E6", "peak_fma", 4, 0, 0, 0, 0, "-", 5, st="-", fl=1),
        row("E6", "bw_read", 1, 128, 0, 0, 0, "-", 5, st="-", fl=0)])
    rr = os.path.join(raw, "rerun.plan")
    subprocess.run([sys.executable, MP, "rerun", raw, rr], check=True)
    got = [" ".join(p) for p in parse_plan(rr)]
    check(got == ["E3 spmm_simd16 1 2048 2048 64 0.1 uniform", "E6 peak_fma 4 - - - - -"],
          f"G2-1 rerun plan: all-flagged points only, probes matched, plan order ({got})")
    with open(os.path.join(raw, "main.plan"), "w") as f:
        f.write("E3 gemm_simd 1 2048 2048 64 0.1 uniform 96:1024:256\n")
    bad = subprocess.run([sys.executable, MP, "rerun", raw, rr], capture_output=True)
    check(bad.returncode != 0, "G2-1: a load-hit point missing from the plan is an error")

    # refine2: the rerun moves one dense point and creates a sign change; only new lines
    rows = []
    for d in mp.DENSITIES:
        rows.append(row("E3", "gemm_simd", 1, 2048, 2048, 64, d, "96:1024:256", 100))
        rows.append(row("E3", "spmm_simd16", 1, 2048, 2048, 64, d, "-", 10 if d <= 0.05 else 200))
    rows[2 * mp.DENSITIES.index(0.05)]["ns_per_call"] = 5   # dense at 0.05 load-hit: 5, so sparse(10) > dense there
    write_csv(os.path.join(raw, "main.csv"), rows)
    write_csv(os.path.join(raw, "rerun.csv"), [row("E3", "gemm_simd", 1, 2048, 2048, 64, 0.05, "96:1024:256", 100)])
    subprocess.run([sys.executable, MP, "refine", os.path.join(raw, "main.csv"), os.path.join(raw, "refine.plan")],
                   check=True)
    r2 = os.path.join(raw, "refine2.plan")
    subprocess.run([sys.executable, MP, "refine2", raw, r2], check=True)
    old = {" ".join(p) for p in parse_plan(os.path.join(raw, "refine.plan"))}
    new = parse_plan(r2)
    ds = sorted({float(p[6]) for p in new})
    check(len(new) == 10 and all(0.05 < d < 0.1 for d in ds) and not ({" ".join(p) for p in new} & old),
          f"G2-1 refine2: R5 on merged medians, only lines refine.plan lacks ({len(new)} new, {len(old)} old)")
    with open(os.path.join(raw, "refine.plan"), "a") as f:
        f.write("\n".join(" ".join(p) for p in new) + "\n")
    subprocess.run([sys.executable, MP, "refine2", raw, r2], check=True)
    check(parse_plan(r2) == [], "G2-1 refine2: nothing new -> comment only")

    print(f"test_make_plans: {sum(results)}/{len(results)} passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
