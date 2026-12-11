#!/usr/bin/env python3
"""plots.py PROCESSED_DIR PLOTS_DIR - the A2 figures, drawn only from the
processed CSVs (every plotted number traces to data/processed/).

  e3_breakeven.png   dense vs sparse time across density, d* marked (R6)
  e2_speedup.png     SIMD-only, threads-only and combined speedups
  roofline.png       achieved GFLOP/s vs model intensity (R9), measured roofs
  e5_workingset.png  GFLOP/s vs square size, cache sizes marked
  e4_structure.png   SpMM speed vs uniform, by structure
  e8_conversion.png  multiplies needed to pay back the conversion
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


def rows(d, name):
    with open(os.path.join(d, name), newline="") as f:
        return list(csv.DictReader(f))


def num(x):
    return float(x) if x not in ("", "nan") else None


def e3(d, out):
    r = rows(d, "e3_breakeven.csv")
    series = sorted({(int(x["m"]), int(x["n"]), int(x["threads"])) for x in r})
    fig, axes = plt.subplots(1, len(series), figsize=(3.2 * len(series), 3.2), sharey=False)
    if len(series) == 1:
        axes = [axes]
    for ax, (m, n, t) in zip(axes, series):
        s = sorted((x for x in r if (int(x["m"]), int(x["n"]), int(x["threads"])) == (m, n, t)),
                   key=lambda x: float(x["density"]))
        dens = [float(x["density"]) * 100 for x in s]
        ax.plot(dens, [float(x["dense_ns"]) / 1e6 for x in s], color=C[0], marker="o", ms=3, label="dense (gemm_simd)")
        ax.plot(dens, [float(x["sparse_ns"]) / 1e6 for x in s], color=C[1], marker="o", ms=3,
                label=f"CSR ({s[0]['sparse_kernel']})")
        dst = num(s[0]["d_star"])
        if dst is not None:
            ax.axvline(dst * 100, color=INK2, linewidth=1, linestyle="--")
            ax.annotate(f"d* = {dst * 100:.3g}%", (dst * 100, ax.get_ylim()[1]), xytext=(4, -12),
                        textcoords="offset points", color=INK, fontsize=8)
        ax.set_xscale("log")
        ax.set_yscale("log")
        ax.set_title(f"{m}x{m}, N={n}, {t} thread{'s' if t > 1 else ''}", fontsize=9, color=INK)
        ax.set_xlabel("density of A (%)")
    axes[0].set_ylabel("time per multiply (ms, median)")
    axes[0].legend(loc="lower right", fontsize=8)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e3_breakeven.png"))
    plt.close(fig)


def e2(d, out):
    r = rows(d, "e2_speedup.csv")
    groups = [("dense", "1"), ("sparse", "0.01"), ("sparse", "0.1")]
    fig, axes = plt.subplots(1, 3, figsize=(10, 3.2))
    for ax, (fam, dens) in zip(axes, groups):
        s = [x for x in r if x["family"] == fam and float(x["density"]) == float(dens)]
        kernels = sorted({x["kernel"] for x in s}, key=lambda k: ("simd" in k, k))
        for i, k in enumerate(kernels):
            v = [x for x in s if x["kernel"] == k and num(x["speedup_vs_scalar_1t"]) is not None]
            ax.plot([int(x["threads"]) for x in v], [float(x["speedup_vs_scalar_1t"]) for x in v],
                    color=C[i], marker="o", ms=4, label=k)
        ax.set_xscale("log", base=2)
        ax.set_xticks([1, 2, 4, 8], ["1", "2", "4", "8 (SMT)"])
        ax.set_yscale("log")
        ax.set_title(f"{fam}" + ("" if fam == "dense" else f", density {float(dens) * 100:g}%"), fontsize=9)
        ax.set_xlabel("threads")
        ax.legend(fontsize=8)
    axes[0].set_ylabel("speedup over scalar, 1 thread")
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e2_speedup.png"))
    plt.close(fig)


def roofline(d, out):
    """Compulsory-traffic model intensity (R9) against measured GFLOP/s. Roofs
    are measured: peak_fma and bw_read at 128 MiB (DRAM); at 1 thread also
    bw_read at 4 MiB (L3) and 1 MiB (L2). An SpMM point above the DRAM roof
    has its inputs in cache, so that roof does not bind there (H8): it is
    drawn hollow, not as a kernel beating its roof."""
    r = rows(d, "e6_roofline.csv")
    roofs = {(x["roof"], x["threads"], x["size_mib"]): num(x["value"]) for x in rows(d, "roofs.csv")}
    fig, axes = plt.subplots(1, 2, figsize=(10, 3.8), sharey=True)
    for ax, t in zip(axes, ("1", "4")):
        pk = roofs.get(("peak_fma", t, ""))
        levels = [("128", "DRAM", INK, "-")] + ([("4", "L3", INK2, "--"), ("1", "L2", INK2, ":")] if t == "1" else [])
        for mib, name, col, ls in levels:
            bw = roofs.get(("bw_read", t, mib))
            if pk and bw:
                ax.plot([0.05, pk / bw, 2000], [0.05 * bw, pk, pk], color=col, linewidth=1.2, linestyle=ls,
                        label=f"measured roof: {pk:.0f} GFLOP/s, {name} read {bw:.1f} GB/s")
        s = [x for x in r if x["threads"] == t]
        for i, (lab, f) in enumerate((("dense gemm_simd", lambda x: x["kernel"] == "gemm_simd"),
                                      ("CSR SpMM", lambda x: x["kernel"].startswith("spmm")))):
            v = [x for x in s if f(x) and num(x["fraction_of_roof"]) is not None and num(x["fraction_of_roof"]) <= 1]
            ax.scatter([float(x["ai_compulsory_model"]) for x in v], [float(x["gflops_exec"]) for x in v],
                       s=14, color=C[i], label=lab, zorder=3, edgecolors="white", linewidths=0.5)
            v = [x for x in s if f(x) and num(x["fraction_of_roof"]) is not None and num(x["fraction_of_roof"]) > 1]
            if v:
                ax.scatter([float(x["ai_compulsory_model"]) for x in v], [float(x["gflops_exec"]) for x in v],
                           s=16, facecolors="none", edgecolors=C[i], linewidths=1, zorder=3,
                           label=f"{lab}, above the DRAM roof (inputs in cache)")
        ax.set_xscale("log")
        ax.set_yscale("log")
        ax.set_xlim(0.05, 2000)
        ax.set_title(f"{t} thread{'s' if t != '1' else ''}" + ("" if t == "1" else " (no cache roofs measured)"),
                     fontsize=9)
        ax.set_xlabel("arithmetic intensity (FLOP/byte, compulsory-traffic model)")
        ax.legend(fontsize=6.5, loc="lower right")
    axes[0].set_ylabel("achieved GFLOP/s (measured)")
    fig.tight_layout()
    fig.savefig(os.path.join(out, "roofline.png"))
    plt.close(fig)


def e5(d, out):
    r = rows(d, "e5_workingset.csv")
    fig, ax = plt.subplots(figsize=(6.4, 3.8))
    keys = sorted({(x["kernel"], x["threads"]) for x in r})
    for i, (k, t) in enumerate(keys):
        v = sorted((x for x in r if (x["kernel"], x["threads"]) == (k, t)), key=lambda x: int(x["n"]))
        ax.plot([int(x["n"]) for x in v], [float(x["gflops_useful"]) for x in v], color=C[i % 8],
                marker="o", ms=3, label=f"{k}, {t}t")
    ax.set_xscale("log", base=2)
    ax.set_yscale("log")
    ax.set_xlabel("n (square: m = k = n; A at 1% for SpMM)")
    ax.set_ylabel("useful GFLOP/s (median)")
    ax.legend(fontsize=7, ncol=2)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e5_workingset.png"))
    plt.close(fig)


def e4(d, out):
    r = rows(d, "e4_structure.csv")
    fig, ax = plt.subplots(figsize=(6.4, 3.4))
    for i, st in enumerate(("uniform", "banded", "powerlaw")):
        v = [x for x in r if x["structure"] == st and num(x["speed_vs_uniform"]) is not None]
        ax.plot([float(x["density"]) * 100 for x in v], [float(x["speed_vs_uniform"]) for x in v],
                color=C[i], marker="o", ms=3, label=st)
    ax.set_xscale("log")
    ax.set_xlabel("density of A (%)")
    ax.set_ylabel("SpMM speed relative to uniform")
    ax.legend(fontsize=8)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e4_structure.png"))
    plt.close(fig)


def e8(d, out):
    r = rows(d, "e8_conversion.csv")
    fig, ax = plt.subplots(figsize=(6.4, 3.4))
    keys = sorted({(x["m"], x["n"], x["multiply_threads"]) for x in r})
    for i, k in enumerate(keys):
        v = [x for x in r if (x["m"], x["n"], x["multiply_threads"]) == k and num(x["multiplies_to_pay_back"])]
        ax.plot([float(x["density"]) * 100 for x in v], [float(x["multiplies_to_pay_back"]) for x in v],
                color=C[i], marker="o", ms=3, label=f"{k[0]}x{k[0]}, N={k[1]}, multiply {k[2]}t")
    ax.axhline(1, color=INK2, linewidth=1, linestyle="--")
    ax.set_xscale("log")
    ax.set_yscale("log")
    ax.set_xlabel("density of A (%)  (no point: conversion never pays back)")
    ax.set_ylabel("multiplies to pay back conversion")
    ax.legend(fontsize=7)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "e8_conversion.png"))
    plt.close(fig)


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    os.makedirs(argv[2], exist_ok=True)
    for f in (e3, e2, roofline, e5, e4, e8):
        f(argv[1], argv[2])


if __name__ == "__main__":
    main(sys.argv)
