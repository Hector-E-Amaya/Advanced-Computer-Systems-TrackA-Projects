#!/usr/bin/env python3
"""plots.py PROCESSED_DIR PLOTS_DIR - the A3 figures, drawn only from the
processed CSVs (every plotted number traces to data/processed/).

  e2_fpr_space.png   measured FPR (95% Wilson interval) vs bits per entry,
                     with each configuration's model FPR
  e3_lookup.png      1-thread throughput vs negative share, one panel per size
  e3_latency.png     p50 / p95 / p99 at N3, 50% negatives
  e3_latency_neg.png p50 and p99 vs negative share at N3 (closing audit)
  e4_insdel.png      cuckoo insert / delete throughput and evictions vs load
  e5_threads.png     throughput vs threads at N3, 50% negatives
  e6_build.png       build time per key, one bar per size
"""
import csv
import os
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

C = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"]
INK, INK2, GRID = "#191919", "#666666", "#e6e6e6"
plt.rcParams.update({"font.size": 9, "axes.edgecolor": INK2, "axes.labelcolor": INK, "xtick.color": INK2,
                     "ytick.color": INK2, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.6,
                     "axes.spines.top": False, "axes.spines.right": False, "lines.linewidth": 2,
                     "legend.frameon": False, "savefig.dpi": 150})
CONFIGS = [("bloom", "0.05"), ("bloom", "0.01"), ("bloom", "0.001"), ("xor", "8"), ("xor", "16"),
           ("cuckoo", "8"), ("cuckoo", "12"), ("cuckoo", "16")]


def name(f, p):
    return f"bloom {float(p) * 100:g}%" if f == "bloom" else f"{f}{p}"


def rows(d, n):
    with open(os.path.join(d, n), newline="") as f:
        return list(csv.DictReader(f))


def color(i):
    return C[i % len(C)]


def e2(d, out):
    r = rows(d, "e2_accuracy.csv")
    fig, ax = plt.subplots(figsize=(6.4, 4))
    for i, (f, p) in enumerate(CONFIGS):
        v = [x for x in r if x["filter"] == f and x["param"] == p]
        bpe = [float(x["bits_per_entry"]) for x in v]
        fpr = [float(x["fpr"]) for x in v]
        lo = [fp - float(x["fpr_lo95"]) for fp, x in zip(fpr, v)]
        hi = [float(x["fpr_hi95"]) - fp for fp, x in zip(fpr, v)]
        ax.errorbar(bpe, fpr, yerr=[lo, hi], fmt="o", ms=4, color=color(i), label=name(f, p), capsize=2)
        ax.scatter([bpe[0]], [float(v[0]["fpr_model"])], marker="_", s=180, color=INK, zorder=4)
    ax.scatter([], [], marker="_", s=180, color=INK, label="model FPR")
    ax.set_xscale("log")
    ax.set_yscale("log")
    ax.set_xlabel("bits per entry (measured)")
    ax.set_ylabel("false-positive rate (10^7 negatives)")
    ax.legend(fontsize=7, ncol=2)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e2_fpr_space.png"))
    plt.close(fig)


def e3(d, out):
    r = rows(d, "e3_lookup.csv")
    ns = sorted({int(x["n"]) for x in r})
    fig, axes = plt.subplots(1, len(ns), figsize=(5 * len(ns), 3.8), sharey=True)
    for ax, n in zip(axes, ns):
        for i, (f, p) in enumerate(CONFIGS):
            v = sorted((float(x["neg_share"]), float(x["mops"])) for x in r
                       if x["filter"] == f and x["param"] == p and int(x["n"]) == n)
            ax.plot([a * 100 for a, _ in v], [b for _, b in v], marker="o", ms=3, color=color(i), label=name(f, p))
        ax.set_title(f"N = {n:,} keys, 1 thread", fontsize=9)
        ax.set_xlabel("negative queries (%)")
    axes[0].set_ylabel("lookups per second (millions, median)")
    axes[-1].legend(fontsize=7, ncol=2)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e3_lookup.png"))
    plt.close(fig)


def e3l(d, out):
    r = [x for x in rows(d, "e3_latency.csv") if float(x["neg_share"]) == 0.5]
    big = max(int(x["n"]) for x in r)
    r = [x for x in r if int(x["n"]) == big]
    fig, ax = plt.subplots(figsize=(7, 3.6))
    w = 0.26
    for j, (col, lab) in enumerate((("p50_ns", "p50"), ("p95_ns", "p95"), ("p99_ns", "p99"))):
        xs, ys = [], []
        for i, (f, p) in enumerate(CONFIGS):
            v = [x for x in r if x["filter"] == f and x["param"] == p]
            if v:
                xs.append(i + (j - 1) * w)
                ys.append(float(v[0][col]))
        ax.bar(xs, ys, width=w - 0.03, color=C[j], label=lab)
    tp99 = max(float(x["timer_p99_ns"]) for x in r)
    ax.axhline(tp99, color=INK2, linestyle="--", linewidth=1, label=f"timer p99 ({tp99:g} ns)")
    ax.set_xticks(range(len(CONFIGS)))
    ax.set_xticklabels([name(f, p) for f, p in CONFIGS], fontsize=7)
    ax.set_ylabel("ns per lookup, timer cost removed")
    ax.set_title(f"N = {big:,} keys, 50% negatives, 1 thread", fontsize=9)
    ax.legend(fontsize=7)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e3_latency.png"))
    plt.close(fig)


def e3ln(d, out):
    """Tail latency vs negative share (the PDF asks for it against the
    negative share, not only at 50%)."""
    r = rows(d, "e3_latency.csv")
    big = max(int(x["n"]) for x in r)
    r = [x for x in r if int(x["n"]) == big]
    fig, axes = plt.subplots(1, 2, figsize=(10, 3.8))
    for ax, (col, lab) in zip(axes, (("p50_ns", "p50"), ("p99_ns", "p99"))):
        for i, (f, p) in enumerate(CONFIGS):
            v = sorted((float(x["neg_share"]), float(x[col])) for x in r if x["filter"] == f and x["param"] == p)
            ax.plot([a * 100 for a, _ in v], [b for _, b in v], marker="o", ms=3, color=color(i), label=name(f, p))
        ax.set_title(f"{lab}, N = {big:,} keys, 1 thread", fontsize=9)
        ax.set_xlabel("negative queries (%)")
        ax.set_ylabel(f"{lab} ns per lookup, timer cost removed")
    axes[-1].legend(fontsize=7, ncol=2)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e3_latency_neg.png"))
    plt.close(fig)


def e4(d, out):
    r = rows(d, "e4_insdel.csv")
    fig, axes = plt.subplots(1, 2, figsize=(10, 3.6))
    for i, p in enumerate(("8", "12", "16")):
        for op, ls in (("insert", "-"), ("delete", "--")):
            v = sorted((float(x["load_lo"]), float(x["mops"]), float(x["evictions_per_op"])) for x in r
                       if x["param"] == p and x["op"] == op)
            mid = [(a + 0.025) * 100 for a, _, _ in v]
            axes[0].plot(mid, [b for _, b, _ in v], linestyle=ls, marker="o", ms=2.5, color=color(5 + i),
                         label=f"cuckoo{p} {op}")
            if op == "insert":
                axes[1].plot(mid, [c for _, _, c in v], marker="o", ms=2.5, color=color(5 + i), label=f"cuckoo{p}")
    axes[0].set_ylabel("operations per second (millions)")
    axes[1].set_ylabel("evictions per insert")
    axes[1].set_yscale("symlog", linthresh=0.01)
    for ax in axes:
        ax.set_xlabel("load during the 5% band (%)")
        ax.legend(fontsize=7)
    axes[0].set_yscale("log")
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e4_insdel.png"))
    plt.close(fig)


def e5(d, out):
    r = rows(d, "e5_threads.csv")
    fig, ax = plt.subplots(figsize=(6.4, 3.8))
    for i, (f, p) in enumerate(CONFIGS):
        v = sorted((int(x["threads"]), float(x["mops"])) for x in r if x["filter"] == f and x["param"] == p)
        ax.plot([a for a, _ in v], [b for _, b in v], marker="o", ms=3, color=color(i), label=name(f, p))
    ax.set_xticks([1, 2, 4, 8])
    ax.set_xticklabels(["1", "2", "4", "8 (SMT)"])
    ax.set_xlabel("threads")
    ax.set_ylabel("lookups per second (millions)")
    ax.set_title("largest N, 50% negatives", fontsize=9)
    ax.legend(fontsize=7, ncol=2)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e5_threads.png"))
    plt.close(fig)


def e6(d, out):
    r = rows(d, "e6_build.csv")
    ns = sorted({int(x["n"]) for x in r})
    fig, ax = plt.subplots(figsize=(7, 3.6))
    w = 0.8 / len(ns)
    for j, n in enumerate(ns):
        ys = []
        for f, p in CONFIGS:
            v = [x for x in r if x["filter"] == f and x["param"] == p and int(x["n"]) == n]
            ys.append(float(v[0]["ns_per_key"]) if v else 0)
        ax.bar([i + (j - (len(ns) - 1) / 2) * w for i in range(len(CONFIGS))], ys, width=w - 0.03, color=C[j], label=f"N = {n:,}")
    ax.set_xticks(range(len(CONFIGS)))
    ax.set_xticklabels([name(f, p) for f, p in CONFIGS], fontsize=7)
    ax.set_ylabel("build time per key (ns, median)")
    ax.legend(fontsize=7)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e6_build.png"))
    plt.close(fig)


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    os.makedirs(argv[2], exist_ok=True)
    for f in (e2, e3, e3l, e3ln, e4, e5, e6):
        f(argv[1], argv[2])


if __name__ == "__main__":
    main(sys.argv)
