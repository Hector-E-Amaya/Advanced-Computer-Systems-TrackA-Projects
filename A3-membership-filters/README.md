# A3: Approximate Membership Filters

Cover page and rubric map. Start with the report.

| Rubric item (PDF, points) | Where |
| --- | --- |
| Implementation (60): blocked Bloom plus XOR and cuckoo, API (insert, query, delete), validation | [src/filters.c](src/filters.c), [src/filters.h](src/filters.h), [tests/](tests/) (23 filter checks, 17 suite checks, 5 mutants), report section 5 |
| Experiment design (35): FPR, load factor, negative share, size sweeps, fair parameters | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) (frozen before data), [scripts/make_plans.py](scripts/make_plans.py), [OVERVIEW.md](OVERVIEW.md), report section 2 |
| Performance results (40): throughput, p50/p95/p99, insert/delete vs load, statistics | report 4.2-4.6; [plots/](plots/) |
| Analysis and insight (30): BPE, FPR and throughput tied to memory accesses, branches and caches | report section 4, recommendations in section 8 |
| Reproducibility and AI use (15) | this README, [env.txt](env.txt), raw data with `meta.txt`, [reports/AI-USE.md](reports/AI-USE.md), report section 6 (correctness issue, FP validation pitfall, measurement artifact) |
| Closing audit: every PDF requirement and rubric item quoted with its evidence and a judgement (answered / partial / missing) | [reports/REQUIREMENTS_AUDIT.md](reports/REQUIREMENTS_AUDIT.md); correctness findings in [reports/AI-USE.md](reports/AI-USE.md), "Closing audit" |

| Also | Where |
| --- | --- |
| Raw data (never edited; the build rerun is added as new files) | [data/raw/b2_20261211T133430Z/](data/raw/b2_20261211T133430Z/) |
| Processed data and verdicts | [data/processed/](data/processed/) (from `scripts/process.py`) |

## Build and test

From this folder in Git Bash (MSYS2 gcc and Python 3 on PATH):

    bash tests/run_tests.sh

## Run the measurements

Laptop on AC power and left alone for about 5 minutes; no elevation:

    bash scripts/run_batch2.sh
    bash scripts/rerun_build.sh data/raw/b2_<time>

The first writes `data/raw/b2_<time>/` (seed 3003, with `meta.txt`, and
the R9 rerun of any load-hit point). The second (gate finding B3-6)
remeasures the 16 build points with the fixed runner into `build_fix.*`.

## Process and plot

    python scripts/process.py data/raw/b2_20261211T133430Z data/processed
    python scripts/plots.py data/processed plots
    python tests/test_process.py data/raw/b2_20261211T133430Z data/processed
