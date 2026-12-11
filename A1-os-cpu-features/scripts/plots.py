#!/usr/bin/env python3
"""plots.py - A1 figures from data/processed/*.csv into plots/*.png.

Usage: python scripts/plots.py [A1_DIR]   (needs matplotlib)

Every number drawn comes from a processed CSV; nothing is computed from raw
data here. Plots only have to regenerate without error (HYPOTHESES.md
rule 11); they are not byte-compared. Each figure's numbers are also in the
report's tables, so no value is shown by color alone.
"""
import csv
import os
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

A1 = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else \
    os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
P = os.path.join(A1, "data", "processed")
OUT = os.path.join(A1, "plots")

# validated categorical order (dataviz reference palette, light mode)
BLUE, ORANGE, AQUA, YELLOW = "#257de0", "#f47230", "#00b894", "#f2a600"
INK, INK2, GRID = "#191919", "#666666", "#e6e6e6"

plt.rcParams.update({
    "font.size": 10, "axes.edgecolor": INK2, "axes.labelcolor": INK, "xtick.color": INK2,
    "ytick.color": INK2, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.8,
    "axes.spines.top": False, "axes.spines.right": False, "legend.frameon": False,
    "lines.linewidth": 2, "axes.axisbelow": True, "lines.markersize": 6, "savefig.dpi": 160,
})


def rows(name):
    with open(os.path.join(P, name), newline="") as fh:
        return list(csv.DictReader(fh))


def save(fig, name):
    os.makedirs(OUT, exist_ok=True)
    fig.tight_layout()
    fig.savefig(os.path.join(OUT, name))
    plt.close(fig)


def m1():
    r = rows("m1_slowdown.csv")
    hyps = ["H1", "H2", "H3", "H4"]
    names = {"H1": "FMA throughput", "H2": "FMA latency", "H3": "DRAM chase", "H4": "stream read"}
    fig, ax = plt.subplots(figsize=(7, 3.6))
    w = 0.36
    for j, (pl, col) in enumerate((("sibling", BLUE), ("other", ORANGE))):
        xs, ys = [], []
        for i, h in enumerate(hyps):
            v = [x for x in r if x["hyp"] == h and x["place"] == pl][0]
            xs.append(i + (j - 0.5) * w)
            ys.append(float(v["S"]))
        bars = ax.bar(xs, ys, w * 0.92, color=col, label=f"co-runner on {pl} " +
                      ("(same core)" if pl == "sibling" else "core"))
        for b, y in zip(bars, ys):
            ax.text(b.get_x() + b.get_width() / 2, y + 0.03, f"{y:.2f}", ha="center", va="bottom",
                    fontsize=8, color=INK)
    ax.axhline(1.0, color=INK2, linewidth=1)
    ax.set_xticks(range(4), [f"{h}\n{names[h]}" for h in hyps])
    ax.set_ylabel("slowdown S = co-run / alone")
    ax.set_title("M1: SMT sibling vs other-core co-runner (median of 11)", loc="left")
    ax.legend(loc="upper left")
    ax.set_ylim(0, max(float(x["S"]) for x in r) * 1.18)
    save(fig, "m1_slowdown.png")


def e2a():
    r = rows("e2a_delta.csv")
    fig, axes = plt.subplots(1, 2, figsize=(10, 3.8), gridspec_kw={"width_ratios": [3, 2]})
    for ax, pages, title, marks in (
            (axes[0], "4k", "4 KiB pages: one line per page", [(64, "L1 DTLB 64"), (2048, "STLB 2048")]),
            (axes[1], "2m_ext" if any(x["pages"] == "2m_ext" for x in r) else "2m",
             "2 MiB pages: one line per page", [(32, "L1 DTLB 32")])):
        s = [x for x in r if x["pages"] == pages]
        n = [int(x["n"]) for x in s]
        ax.plot(n, [float(x["test_median_ns"]) for x in s], "-o", color=BLUE, label="test")
        ax.plot(n, [float(x["control_median_ns"]) for x in s], "-s", color=ORANGE,
                label="packed 2 MiB control")
        ax.plot(n, [float(x["delta_ns"]) for x in s], "--^", color=AQUA, label="Delta = test - control")
        for v, lab in marks:
            ax.axvline(v, color=INK2, linewidth=1, linestyle=":")
            ax.text(v, ax.get_ylim()[1] * 0.92, " " + lab, color=INK2, fontsize=8)
        ax.set_xscale("log", base=2)
        ax.set_xlabel("N (pages touched)")
        ax.set_ylabel("ns per access")
        ax.set_title(title, loc="left")
    axes[0].legend(loc="upper left")
    fig.suptitle("E2a: translation cost isolated from caches (median of 11)", x=0.01, ha="left")
    save(fig, "e2a_tlb.png")


def e2b():
    r = rows("e2b_benefit.csv")
    fig, ax = plt.subplots(figsize=(5, 3.4))
    xs = range(len(r))
    ys = [float(x["B"]) for x in r]
    bars = ax.bar(xs, ys, 0.5, color=BLUE)
    for b, y in zip(bars, ys):
        ax.text(b.get_x() + b.get_width() / 2, y + 0.01, f"{y:.3f}", ha="center", va="bottom", fontsize=9)
    ax.axhline(1.0, color=INK2, linewidth=1)
    ax.axhline(1.20, color=INK2, linewidth=1, linestyle=":")
    ax.text(len(r) - 0.5, 1.205, "H9 predicted >= 1.20", ha="right", va="bottom", fontsize=8, color=INK2)
    ax.set_xticks(list(xs), [x["W"] for x in r])
    ax.set_xlabel("working set W (random chase over every line)")
    ax.set_ylabel("B = time 4 KiB / time 2 MiB")
    ax.set_ylim(0.8, 1.3)
    ax.set_title("E2b: large-page benefit", loc="left")
    save(fig, "e2b_benefit.png")


def interaction():
    r = rows("interaction.csv")
    ns = sorted({int(x["n"]) for x in r})
    fig, ax = plt.subplots(figsize=(7, 3.6))
    w = 0.26
    series = [("alone", "delta_alone_ns", INK2), ("sibling", "delta_corun_ns", BLUE),
              ("other", "delta_corun_ns", ORANGE)]
    for j, (lab, col, c) in enumerate(series):
        ys = []
        for n in ns:
            pl = "sibling" if lab == "alone" else lab
            v = [x for x in r if int(x["n"]) == n and x["place"] == pl][0]
            ys.append(float(v[col]))
        xs = [i + (j - 1) * w for i in range(len(ns))]
        bars = ax.bar(xs, ys, w * 0.92, color=c, label={"alone": "victim alone", "sibling": "co-runner on sibling",
                                                         "other": "co-runner on other core"}[lab])
        for b, y in zip(bars, ys):
            ax.text(b.get_x() + b.get_width() / 2, y + 0.8, f"{y:.1f}", ha="center", va="bottom", fontsize=8)
    ax.set_xticks(range(len(ns)), [f"N = {n} pages/thread\n(pair {2 * n})" for n in ns])
    ax.set_ylabel("translation cost Delta (ns/access)")
    ax.set_title("Interaction: 4 KiB translation cost with a co-runner (Delta = 4 KiB - packed 2 MiB)",
                 loc="left", fontsize=10)
    ax.legend(loc="upper left")
    save(fig, "interaction.png")


def vtune():
    r = {x["run"]: x for x in rows("vtune.csv")}
    ns = [64, 512, 1024, 1536, 8192]
    fig, ax = plt.subplots(figsize=(6, 3.4))
    walks = [float(r[f"H10_4k_n{n}"]["walks_per_load"]) for n in ns]
    stlb = [float(r[f"H10_4k_n{n}"]["stlb_hits_per_load"]) for n in ns]
    ax.plot(ns, stlb, "-s", color=ORANGE, label="STLB hits per load")
    ax.plot(ns, walks, "-o", color=BLUE, label="page walks per load")
    for n, y in zip(ns, walks):
        ax.text(n, y + 0.03, f"{y:.2f}", ha="center", fontsize=8, color=INK)
    ax.set_xscale("log", base=2)
    ax.set_xlabel("N (4 KiB pages, E2a chase)")
    ax.set_ylabel("events per retired load")
    ax.set_ylim(0, 1.1)
    ax.set_title("H10: VTune DTLB counters", loc="left")
    ax.legend(loc="center left")
    save(fig, "vtune_h10.png")


def main():
    for fn in (m1, e2a, e2b, interaction, vtune):
        fn()
    print("plots.py: wrote 5 figures to plots/")


if __name__ == "__main__":
    main()
