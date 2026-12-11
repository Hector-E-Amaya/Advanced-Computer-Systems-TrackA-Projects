# A2: Dense vs. Sparse Matrix Multiplication

Cover page and rubric map. Start with the report.

| Rubric item (PDF, points) | Where |
| --- | --- |
| Implementation correctness (60): dense GEMM and CSR SpMM, scalar / SIMD / threaded, tests, robust threading | [src/](src/), [tests/](tests/) (33 kernel checks, 20 suite checks, 4 mutants), report section 5 |
| Experimental design (35): density, size, structure, layout, SIMD and thread sweeps, controls | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) (frozen before data), [scripts/make_plans.py](scripts/make_plans.py), [OVERVIEW.md](OVERVIEW.md), report section 2 |
| Break-even and roofline analysis (45) | report 4.2 (d* per series, refined brackets), 4.5 (measured roofs, model intensities), 4.7 (conversion payback); [plots/e3_breakeven.png](plots/e3_breakeven.png), [plots/roofline.png](plots/roofline.png), [plots/e8_conversion.png](plots/e8_conversion.png) |
| Reproducibility and AI use (20) | this README, [env.txt](env.txt), raw data with `meta.txt`, [reports/AI-USE.md](reports/AI-USE.md), AI-resilience checkpoint in report section 6 |
| Report quality (30): plots, conclusions, limitations, recommendations | [reports/A2_REPORT.md](reports/A2_REPORT.md) sections 3, 4, 7, 8 |
| Closing audit: every PDF requirement and rubric item quoted with its evidence and a judgement (answered / partial / missing) | [reports/REQUIREMENTS_AUDIT.md](reports/REQUIREMENTS_AUDIT.md); correctness findings in [reports/AI-USE.md](reports/AI-USE.md), "Closing audit" |

| Also | Where |
| --- | --- |
| Raw data (never edited; the gate rerun is added as new files) | [data/raw/b2_20261211T130356Z/](data/raw/b2_20261211T130356Z/) |
| Processed data and verdicts | [data/processed/](data/processed/) (from `scripts/process.py`) |
| Plots | [plots/](plots/) (from `scripts/plots.py`) |

## Build and test

From this folder in Git Bash (MSYS2 gcc and Python 3 on PATH):

    bash tests/run_tests.sh

It builds into `build/` (ignored by git), runs `test_a2` (every kernel at
every thread count against the FP64 reference), checks the generated code
of the scalar kernels (no packed instructions, with a negative control),
the runner's failure paths and CSV invariants, the plan and processing
tests, and builds four deliberate bugs that must each be caught.

## Run the measurements

Laptop on AC power and left alone for about 12 minutes; no elevation:

    bash scripts/run_batch2.sh
    bash scripts/rerun_flagged.sh data/raw/b2_<time>

The first writes `data/raw/b2_<time>/` (tune, main and refine stages, seed
2002, with `meta.txt`). The second (gate finding G2-1) measures again the
points whose repetitions were all busy-flagged and adds `rerun.*`,
`refine2.*` and `rerun_meta.txt` to the same folder.

## Process and plot

    python scripts/process.py data/raw/b2_20261211T130356Z data/processed
    python scripts/plots.py data/processed plots
    python tests/test_process.py data/raw/b2_20261211T130356Z data/processed

The last command reprocesses the raw data twice and checks that the
output is byte-identical and equal to the committed `data/processed/`.
Git stores the raw CSVs with LF line endings (`.gitattributes`); the
processing reads either.
