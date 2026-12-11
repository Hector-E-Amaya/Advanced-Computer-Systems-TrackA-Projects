#!/usr/bin/env python3
"""plots.py PROCESSED_DIR PLOTS_DIR - the A4 figures, drawn only from the
processed CSVs (every plotted number traces to data/processed/).

  e2_throughput.png  throughput vs threads, coarse vs striped, per workload
                     and table size (E2)
  e2_speedup.png     speedup S(p) vs threads with the ideal line (E2)
  e3_rwlock.png      lookup and mixed: coarse vs coarse_rw vs striped (E3)
  e4a_counters.png   ns per increment vs counter spacing (E4a)
  e4b_e5_ratios.png  unpadded/padded stripes (E4b) and shared/per-stripe
                     count (E5) vs threads
  e6_latency.png     p50 and p99 per operation vs threads (E6)
  bimodal.png        repetition ns/op vs thread imbalance for the bimodal
                     points (post-hoc)
"""
import csv
import os
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.ticker import NullFormatter, ScalarFormatter  # noqa: E402

C = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"]
INK, INK2, GRID = "#191919", "#666666", "#e6e6e6"
plt.rcParams.update({"font.size": 9, "axes.edgecolor": INK2, "axes.labelcolor": INK, "xtick.color": INK2,
                     "ytick.color": INK2, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.6,
                     "axes.spines.top": False, "axes.spines.right": False, "lines.linewidth": 2,
                     "legend.frameon": False, "savefig.dpi": 150})
WORKLOADS = ["lookup", "insert", "update", "mixed"]
STRAT = {"coarse": (C[1], "--", "s"), "coarse_rw": (C[3], "-.", "^"), "striped": (C[0], "-", "o")}


def rows(d, n):
    with open(os.path.join(d, n), newline="") as f:
        return list(csv.DictReader(f))


def series(r, x, y, **eq):
    v = [a for a in r if all(a[k] == str(w) for k, w in eq.items())]
    v.sort(key=lambda a: float(a[x]))
    return [float(a[x]) for a in v], [float(a[y]) for a in v]


def ns_of(r):
    return sorted({int(a["n"]) for a in r})


def e2(d, out, col, fname, ylabel, ideal):
    r = [a for a in rows(d, "e2_scaling.csv") if a["exp"] == "E2"]
    ns = ns_of(r)
    fig, axes = plt.subplots(len(WORKLOADS), len(ns), figsize=(9.6, 9), sharex=True)
    for i, w in enumerate(WORKLOADS):
        for j, n in enumerate(ns):
            ax = axes[i][j]
            for s in ("coarse", "striped"):
                c, ls, m = STRAT[s]
                x, y = series(r, "threads", col, workload=w, strategy=s, n=n)
                ax.plot(x, y, ls, marker=m, ms=4, color=c, label=s)
            if ideal:
                ax.plot([1, 8], [1, 8], ":", lw=1, color=INK2, label="ideal S(p) = p")
            ax.set_xticks([1, 2, 4, 8])
            if i == 0:
                ax.set_title(f"n = {n:,} keys", fontsize=9)
            if j == 0:
                ax.set_ylabel(f"{w}\n{ylabel}")
            if i == len(WORKLOADS) - 1:
                ax.set_xlabel("threads (8 = all four cores with SMT)")
    axes[0][-1].legend(fontsize=7)
    fig.tight_layout()
    fig.savefig(os.path.join(out, fname))
    plt.close(fig)


def e3(d, out):
    r = rows(d, "e2_scaling.csv")
    ns = ns_of(r)
    fig, axes = plt.subplots(2, len(ns), figsize=(9.6, 5.2), sharex=True)
    for i, w in enumerate(("lookup", "mixed")):
        for j, n in enumerate(ns):
            ax = axes[i][j]
            for s in ("coarse", "coarse_rw", "striped"):
                c, ls, m = STRAT[s]
                x, y = series(r, "threads", "mops", workload=w, strategy=s, n=n)
                ax.plot(x, y, ls, marker=m, ms=4, color=c, label=s)
            ax.set_xticks([1, 2, 4, 8])
            if i == 0:
                ax.set_title(f"n = {n:,} keys", fontsize=9)
            if j == 0:
                ax.set_ylabel(f"{w}\nMops/s (median)")
            if i == 1:
                ax.set_xlabel("threads")
    axes[0][-1].legend(fontsize=7)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e3_rwlock.png"))
    plt.close(fig)


def e4a(d, out):
    r = rows(d, "e4a_counters.csv")
    cases = [("1", "spread", "1 thread"), ("2", "smt", "2 threads, SMT siblings"),
             ("2", "spread", "2 threads, 2 cores"), ("4", "spread", "4 threads, 4 cores")]
    fig, axes = plt.subplots(1, 2, figsize=(9.6, 3.8), sharey=True)
    for ax, kind in zip(axes, ("plain", "atomic")):
        for i, (t, place, lab) in enumerate(cases):
            x, y = series(r, "stride_bytes", "ns_per_increment", kind=kind, threads=t, place=place)
            ax.plot(x, y, marker="o", ms=4, color=C[i], label=lab)
        ax.set_xscale("log", base=2)
        ax.set_xticks([8, 64, 128], ["8 (same line)", "64", "128"])
        ax.set_yscale("log")
        ax.set_yticks([2, 5, 10, 20, 50])
        ax.yaxis.set_major_formatter(ScalarFormatter())
        ax.yaxis.set_minor_formatter(NullFormatter())
        ax.set_title(f"{kind} increments, one counter per thread", fontsize=9)
        ax.set_xlabel("spacing between counters (bytes)")
    axes[0].set_ylabel("ns per increment (median, log)")
    axes[1].legend(fontsize=7)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e4a_counters.png"))
    plt.close(fig)


def e4b_e5(d, out):
    b, g = rows(d, "e4b_padding.csv"), rows(d, "e5_gsize.csv")
    fig, axes = plt.subplots(1, 2, figsize=(9.6, 3.8), sharey=True)
    for i, k in enumerate(("16", "1024")):
        x, y = series(b, "threads", "unpadded_over_padded", stripes=k)
        axes[0].plot(x, y, marker="o", ms=4, color=C[i], label=f"{k} stripes")
    axes[0].set_title("E4b: unpadded / padded stripe locks (update, n = 1e5)", fontsize=9)
    for i, w in enumerate(("lookup", "update")):
        x, y = series(g, "threads", "gsize_over_striped", workload=w)
        axes[1].plot(x, y, marker="o", ms=4, color=C[i + 2], label=w)
    axes[1].set_title("E5: one shared count / per-stripe counts (n = 1e5)", fontsize=9)
    axes[0].set_ylabel("ratio of median ns/op (1 = no effect)")
    for ax in axes:
        ax.axhline(1, color=INK2, lw=1)
        ax.set_xticks([1, 2, 4, 8])
        ax.set_xlabel("threads")
        ax.legend(fontsize=7)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e4b_e5_ratios.png"))
    plt.close(fig)


def e6(d, out):
    r = rows(d, "e6_latency.csv")
    ns = ns_of(r)
    fig, axes = plt.subplots(1, 2, figsize=(9.6, 4.6), sharey=True)
    for ax, w in zip(axes, ("lookup", "mixed")):
        i = 0
        for s in ("coarse", "striped"):
            for n in ns:
                x, y = series(r, "threads", "p99_ns", workload=w, strategy=s, n=n)
                _, y50 = series(r, "threads", "p50_ns", workload=w, strategy=s, n=n)
                ax.plot(x, y, STRAT[s][1], marker="o", ms=4, color=C[i], label=f"{s}, n = {n:,} p99")
                ax.plot(x, y50, ":", marker=".", lw=1, color=C[i], label=f"{s}, n = {n:,} p50")
                i += 1
        ax.set_yscale("log")
        ax.set_xticks([1, 4, 8])
        ax.set_title(f"{w}: per-operation latency, timer cost removed", fontsize=9)
        ax.set_xlabel("threads")
    axes[0].set_ylabel("ns per operation (median of repetitions, log)")
    h, lab = axes[0].get_legend_handles_labels()
    fig.legend(h, lab, loc="lower center", ncol=4, fontsize=7)
    fig.tight_layout(rect=(0, 0.12, 1, 1))
    fig.savefig(os.path.join(out, "e6_latency.png"))
    plt.close(fig)


def bimodal(d, out):
    r = rows(d, "bimodal_reps.csv")
    keys = []
    for a in r:
        k = (a["exp"], a["workload"], a["strategy"], a["stripes"], a["n"], a["threads"])
        if k not in keys:
            keys.append(k)
    upd = [k for k in keys if k[1] == "update"]
    oth = [k for k in keys if k[1] != "update"]
    fig, axes = plt.subplots(1, 2, figsize=(9.6, 4))
    for ax, ks, title in ((axes[0], upd, "update points"), (axes[1], oth, "insert, mixed and lookup points")):
        for i, k in enumerate(ks):
            v = [a for a in r if (a["exp"], a["workload"], a["strategy"], a["stripes"], a["n"], a["threads"]) == k]
            ax.scatter([float(a["thread_imbalance"]) for a in v], [float(a["ns_per_op"]) for a in v], s=18,
                       color=C[i % len(C)], edgecolor="white", linewidth=0.5,
                       label=f"{k[0]} {k[1]} {k[2]} n={int(k[4]):.0e} {k[5]}T")
        ax.set_title(f"bimodal {title} (one dot per repetition)", fontsize=9)
        ax.set_xlabel("thread imbalance (slowest / fastest thread time)")
        ax.legend(fontsize=6)
    axes[0].set_ylabel("ns per operation")
    fig.tight_layout()
    fig.savefig(os.path.join(out, "bimodal.png"))
    plt.close(fig)


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    d, out = argv[1], argv[2]
    os.makedirs(out, exist_ok=True)
    e2(d, out, "mops", "e2_throughput.png", "Mops/s (median)", False)
    e2(d, out, "speedup", "e2_speedup.png", "speedup S(p)", True)
    for f in (e3, e4a, e4b_e5, e6, bimodal):
        f(d, out)


if __name__ == "__main__":
    main(sys.argv)
