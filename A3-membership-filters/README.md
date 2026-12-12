# Project A3: Approximate Membership Filters (submission)
ECSE 4320/6320 Advanced Computer Systems, Track A project (180 points).

A blocked Bloom filter (the PDF's baseline), an XOR filter (static, 8- and
16-bit fingerprints) and a cuckoo filter (dynamic: insert, lookup and
delete; 8-, 12- and 16-bit fingerprints), all written for this project.
Measured for bits per entry against false-positive rate, lookup throughput
and tail latency against the negative-lookup share, cuckoo inserts and
deletes against load, read-only thread scaling and build cost, on an
Intel Core i3-1125G4 (Tiger Lake, 4 cores / 8 threads), Windows 11, gcc
16.2.

**Report: [reports/REPORT.md](reports/REPORT.md)**

## Deliverables
| Deliverable (PDF) | Where |
|---|---|
| Code, build/run scripts, plotting scripts, raw data, processed data, README | `src/`, `scripts/`, `tests/`, `data/raw/`, `data/processed/`, `scripts/plots.py`, this README |
| Controlled methodology: hardware, OS, compiler, flags, SMT, pinning, frequency, repetitions | REPORT section 1; [env.txt](env.txt) |
| Hypothesis-driven experiments | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) (committed in ef11fea, before any measurement); scored in REPORT section 9 |
| Correctness and sanity checks | `tests/test_a3.c` (23 checks), `tests/run_tests.sh` (17 checks), 5 mutants, a false-negative check of every measured filter before timing; [reports/IMPLEMENTATION.md](reports/IMPLEMENTATION.md) |
| Negative / failure case | REPORT section 8.2 (catalog of every case) |
| AI-use note | [reports/AI-USE.md](reports/AI-USE.md) (includes the student's decisions and concerns) |
| Plots and tables | `plots/` (7 figures), [reports/RESULTS_TABLES.md](reports/RESULTS_TABLES.md) (every processed CSV, generated) |
| Requirement-by-requirement check against the PDF | [reports/REQUIREMENTS_AUDIT.md](reports/REQUIREMENTS_AUDIT.md) |

## Required experiments and plots
| PDF item | Plot / evidence | Report |
|---|---|---|
| Space vs. accuracy: measured bits per entry and FPR on an independent negative set | `plots/e2_fpr_space.png`, `e2_accuracy.csv` (10^7 negatives, Wilson intervals) | section 2 |
| Lookup throughput vs. negative-lookup share | `plots/e3_lookup.png`, `e3_lookup.csv` | section 3.1 |
| Tail latency (p50/p95/p99) vs. negative-lookup share | `plots/e3_latency.png`, `plots/e3_latency_neg.png`, `e3_latency.csv` | section 3.2 |
| Insert/delete throughput vs. load factor, with failures and evictions | `plots/e4_insdel.png`, `e4_insdel.csv`, `e6_build.csv` | section 4 |
| Read-only thread scaling | `plots/e5_threads.png`, `e5_threads.csv` | section 5 |
| Build cost (bulk insert) | `plots/e6_build.png`, `e6_build.csv` | section 6 |
| A subtle correctness issue, FP validation pitfall or measurement artifact | the Bloom FPR bug, the build-timing artifact, the sizing error | section 8.1 |

## Rubric map (180 points)
| Category | Where |
|---|---|
| Implementation (60) | [reports/IMPLEMENTATION.md](reports/IMPLEMENTATION.md) (filter internals and every correctness check); `src/filters.c`, `src/filters.h`; `tests/` |
| Experiment design (35) | REPORT section 1 (configuration and methodology), the "Expected" line that opens each experiment section; HYPOTHESES; `scripts/make_plans.py`; [OVERVIEW.md](OVERVIEW.md) |
| Performance results (40) | REPORT sections 2-6, one per required experiment |
| Analysis and insight (30) | REPORT section 7 (each learning goal tied to internals and caches), with sections 2-6; recommendations in section 11 |
| Reproducibility and AI-use (15) | REPORT section 8, [reports/AI-USE.md](reports/AI-USE.md); Reproduce below |

## Layout
- `src/` `filters.c` / `filters.h` (the three filters and their FPR models), `keys.h` (seeded disjoint key sets), `a3bench.c` (plan-driven runner), `pool.c` (pinned thread pool from A2), `plat_*.c` (Windows and POSIX layers)
- `tests/` `test_a3.c` (filter checks and mutants), `run_tests.sh` (whole suite), `test_make_plans.py`, `test_process.py`
- `scripts/` build, plan generation, the measurement run, the build rerun, the N2 extension, processing, plots
- `data/raw/` `b2_20261211T133430Z/` (the main run, `build_fix.*`, the B3-6 rerun, and `mid.*`, the N2 extension, each with its `meta.txt`)
- `data/processed/` processed tables and verdicts
- `plots/` figures used by the report
- `reports/` REPORT, IMPLEMENTATION (filter internals and correctness checks), RESULTS_TABLES (generated), HYPOTHESES, AI-USE, DEVELOPMENT_LOG, REQUIREMENTS_AUDIT
- `OVERVIEW.md` the plan logged before any code; `env.txt` the environment capture

## Reproduce (Git Bash with MSYS2 gcc and Python 3; no elevation)
```bash
bash tests/run_tests.sh                        # build, every check, the 5 mutants
bash scripts/run_batch2.sh                     # AC power, machine idle, about 5 minutes -> data/raw/b2_<time>/
bash scripts/rerun_build.sh data/raw/b2_<time> # B3-6: remeasure the 16 build points -> build_fix.*
bash scripts/run_mid.sh data/raw/b2_<time>     # extension: the 56 lookup/latency/build points at N2 -> mid.*
python scripts/process.py data/raw/b2_20261211T133430Z data/processed
python scripts/plots.py data/processed plots
python ../tools/results_tables.py .             # reports/RESULTS_TABLES.md
python tests/test_process.py data/raw/b2_20261211T133430Z data/processed
```
The last command reprocesses the raw data and checks that the output is
byte-identical to the committed `data/processed/` and
`reports/RESULTS_TABLES.md`.
