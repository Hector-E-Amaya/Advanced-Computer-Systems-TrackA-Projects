# Project A2: Dense vs. Sparse Matrix Multiplication (submission)
ECSE 4320/6320 Advanced Computer Systems, Track A project (190 points).

Dense GEMM (naive, cache-tiled, and an AVX2 + FMA register-blocked
micro-kernel) against CSR sparse x dense multiplication (scalar and AVX2,
row- and column-major B), all written for this project with no BLAS, on a
pinned thread pool at 1, 2, 4 and 8 threads. Measured on an Intel Core
i3-1125G4 (Tiger Lake, 4 cores / 8 threads), Windows 11, gcc 16.2, FP32
with every result checked against an FP64 reference. The optional GPU
extension was not done (no GPU).

**Report: [reports/REPORT.md](reports/REPORT.md)**

## Deliverables
| Deliverable (PDF) | Where |
|---|---|
| Code, build/run scripts, plotting scripts, raw data, processed data, README | `src/`, `scripts/`, `tests/`, `data/raw/`, `data/processed/`, `scripts/plots.py`, this README |
| Controlled methodology: hardware, OS, compiler, flags, SMT, pinning, frequency, repetitions | REPORT section 2; [env.txt](env.txt) |
| Hypothesis-driven experiments | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) (committed in 916fdab, before any measurement); scored in REPORT section 5 |
| Correctness and sanity checks | `tests/test_a2.c` (33 checks), `tests/run_tests.sh` (20 checks), 4 mutants, an FP64 check of every point before it is timed; REPORT section 1.1 |
| Negative / failure case | REPORT section 4.1 (AI-resilience case) and the catalog of every case in 4.2 |
| AI-use note | [reports/AI-USE.md](reports/AI-USE.md) (includes the student's decisions and concerns) |
| Plots and tables | `plots/` (6 figures), [reports/RESULTS_TABLES.md](reports/RESULTS_TABLES.md) (every processed CSV, generated) |
| Requirement-by-requirement check against the PDF | [reports/REQUIREMENTS_AUDIT.md](reports/REQUIREMENTS_AUDIT.md) |

## Required experiments and plots
| PDF item | Plot / evidence | Report |
|---|---|---|
| Correctness and baselines: dense and sparse validated; scalar and SIMD single-thread baselines | `checks.csv` (max err/bound 0.99), `tests/test_a2.c`, `e2_speedup.csv` | sections 1.1, 3.1 |
| SIMD-only, threads-only and combined speedups | `plots/e2_speedup.png`, `e2_speedup.csv` | section 3.1 |
| Density break-even with the cross-over marked | `plots/e3_breakeven.png`, `e3_breakeven.csv` | section 3.2 |
| Sparsity structure (uniform, banded, power-law) | `plots/e4_structure.png`, `e4_structure.csv` | section 3.3 |
| Working-set transitions across cache levels | `plots/e5_workingset.png`, `e5_workingset.csv` | section 3.4 |
| Roofline with measured bandwidth and peak FLOPs | `plots/roofline.png`, `roofs.csv`, `e6_roofline.csv` | section 3.5 |
| Data layout and tiling (row- vs column-major B, GEMM tiles, SpMM tile width) | `e7_tuning.csv`, `winners.txt` | section 3.6 |
| Conversion cost and amortization | `plots/e8_conversion.png`, `e8_conversion.csv` | section 3.7 |
| AI-resilience checkpoint: an "optimized" implementation that loses | `e7_tuning.csv`, `e2_speedup.csv` | section 4.1 |

## Rubric map (190 points)
| Category | Where |
|---|---|
| Implementation correctness (60) | REPORT section 1; `src/`; `tests/` |
| Experimental design (35) | REPORT section 2; HYPOTHESES; `scripts/make_plans.py`; [OVERVIEW.md](OVERVIEW.md) |
| Break-even and roofline analysis (45) | REPORT section 3 (3.2 break-even, 3.5 roofline, 3.7 conversion) |
| Reproducibility and AI-use (20) | REPORT section 4, [reports/AI-USE.md](reports/AI-USE.md); Reproduce below |
| Report quality (30) | REPORT headline, embedded plots, limitations (section 6), recommendations (section 7) |

## Layout
- `src/` `scalar.c` and `simd.c` (the kernels), `matrix.c` (generators, CSR conversion, FP64 check), `pool.c` and `job.c` (pinned thread pool and work split), `a2bench.c` (plan-driven runner), `plat_*.c` (Windows and POSIX layers)
- `tests/` `test_a2.c` (kernel checks and mutants), `run_tests.sh` (whole suite), `test_make_plans.py`, `test_process.py`
- `scripts/` build, plan generation, the measurement run, the flagged-point rerun, processing, plots
- `data/raw/` `b2_20261211T130356Z/` (tune, main, refine, and the G2-1 rerun and refine2, with `meta.txt` and `rerun_meta.txt`)
- `data/processed/` processed tables and verdicts
- `plots/` figures used by the report
- `reports/` REPORT, RESULTS_TABLES (generated), HYPOTHESES, AI-USE, REQUIREMENTS_AUDIT
- `OVERVIEW.md` the plan approved before any code; `env.txt` the environment capture

## Reproduce (Git Bash with MSYS2 gcc and Python 3; no elevation)
```bash
bash tests/run_tests.sh                          # build, every check, the 4 mutants
bash scripts/run_batch2.sh                       # AC power, machine idle, about 12 minutes -> data/raw/b2_<time>/
bash scripts/rerun_flagged.sh data/raw/b2_<time> # G2-1: rerun the all-flagged points, then refine2
python scripts/process.py data/raw/b2_20261211T130356Z data/processed
python scripts/plots.py data/processed plots
python ../tools/results_tables.py .               # reports/RESULTS_TABLES.md
python tests/test_process.py data/raw/b2_20261211T130356Z data/processed
```
The last command reprocesses the raw data twice and checks that the
output is byte-identical to the committed `data/processed/` and
`reports/RESULTS_TABLES.md`. Git stores the raw CSVs with LF line endings
(`.gitattributes`); the processing reads either.
