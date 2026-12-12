# Project A4: Concurrent Data Structures and Memory Coherence (submission)
ECSE 4320/6320 Advanced Computer Systems, Track A project (130 points).

A hash table (separate chaining, integer keys and values, `insert` /
`find` / `erase`) behind one global lock, the PDF's mandatory baseline,
compared with the same table behind lock striping (1024 stripes), plus
reader-writer, unpadded-stripe and shared-count variants. Measured on an
Intel Core i3-1125G4 (Tiger Lake, 4 cores / 8 threads), Windows 11, gcc
16.2, with Intel VTune for the hardware counters (Linux `perf` is not
available on Windows).

**Report: [reports/REPORT.md](reports/REPORT.md)**

## Deliverables
| Deliverable (PDF) | Where |
|---|---|
| Code, build/run scripts, plotting scripts, raw data, processed data, README | `src/`, `scripts/`, `tests/`, `data/raw/`, `data/processed/`, `scripts/plots.py`, this README |
| Controlled methodology: hardware, OS, compiler, flags, SMT, pinning, frequency, repetitions | REPORT section 1; [env.txt](env.txt) |
| Hypothesis-driven experiments | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) (committed in 578a4f0, before any measurement); scored in REPORT section 7 |
| Invariants, lock ordering, deadlock avoidance, memory-safety assumptions | [src/ht.c](src/ht.c) header; REPORT section 2 |
| Correctness and sanity checks | `tests/test_a4.c` (59 checks), 5 mutants, the runner's invariant gate after every timed repetition; [reports/IMPLEMENTATION.md](reports/IMPLEMENTATION.md); REPORT sections 2 and 3.1 |
| Negative / failure case | REPORT section 6.2 (catalog of every case) |
| AI-use note | [reports/AI-USE.md](reports/AI-USE.md) (includes the student's decisions and concerns) |
| Plots and tables | `plots/` (7 figures), [reports/RESULTS_TABLES.md](reports/RESULTS_TABLES.md) (every processed CSV, generated) |
| Requirement-by-requirement check against the PDF | [reports/REQUIREMENTS_AUDIT.md](reports/REQUIREMENTS_AUDIT.md) |

## Required experiments and analysis
| PDF item | Plot / evidence | Report |
|---|---|---|
| Coarse-grained baseline (one global lock) and a second strategy (lock striping) | `plots/e2_throughput.png`, `plots/e2_speedup.png`, `e2_scaling.csv` | sections 2, 4.1, 4.2 |
| Randomized multi-thread stress compared with a sequential reference | `tests/test_a4.c` (overlapping-key and disjoint-partition stress) | section 3.1 |
| ThreadSanitizer / Helgrind | `tests/run_tests.sh` (Linux build) | section 3.1 |
| False sharing: padded vs unpadded counters and stripe metadata | `plots/e4a_counters.png`, `plots/e4b_e5_ratios.png`, `e4a_counters.csv`, `e4b_padding.csv` | sections 3.2, 3.3 |
| Lookup-only, insert-only, update-heavy, mixed 70/30 workloads | `e2_scaling.csv` | sections 4.1, 4.2 |
| Dataset sizes 10^4 to 10^6 keys | `e2_scaling.csv` (10^4, 10^5, 10^6) | sections 4.1, 4.2 |
| Thread scaling 1, 2, 4, 8 (8 = every logical CPU) | `plots/e2_speedup.png` | section 4 |
| Throughput, speedup, p95/p99 latency | `e2_scaling.csv`, `plots/e6_latency.png`, `e6_latency.csv` | sections 4, 5.3 |
| LLC misses, cycles, coherence counters | `e7_counters.csv`, `e7_verdicts.csv` (VTune) | section 5.2 |
| Why the fine-grained design helps or hurts; contention points and coherence hot spots | `plots/e3_rwlock.png`, `e5_gsize.csv`, `e7_counters.csv` | sections 4, 5 |
| Amdahl's law and coherence reasoning | Karp-Flatt in `e2_scaling.csv` | sections 4.1, 4.2, 5.2 |
| One concurrency bug AI-generated code could easily miss | mutants in `src/ht.c`, `tests/test_a4.c` | section 6.1 |

## Rubric map (130 points)
| Category | Where |
|---|---|
| Correctness and implementation (25) | REPORT section 2 (design, invariants, lock order) and 3.1 (stress, race detection); [reports/IMPLEMENTATION.md](reports/IMPLEMENTATION.md) (every check); `src/ht.c` header; `tests/` |
| Synchronization comparison (25) | REPORT section 4 |
| Stress/race/false-sharing tests (20) | REPORT section 3 |
| Experimental rigor (20) | REPORT section 1 (configuration, controls, run checks); counters in section 5.2; `scripts/`, `tests/` |
| Analysis and insight (25) | REPORT section 5 (contention, coherence, Amdahl), with 4.1 and 4.2 |
| Report and AI-use quality (15) | REPORT section 6, [reports/AI-USE.md](reports/AI-USE.md); limitations in section 8 |

## Layout
- `src/` `ht.c` / `ht.h` (the table, its invariants and lock order), `a4bench.c` (plan-driven runner), `pool.c` (pinned thread pool), `plat_*.c` (Windows and POSIX layers)
- `tests/` `test_a4.c` (table checks, stress, mutants), `run_tests.sh` (whole suite; ThreadSanitizer and Helgrind on Linux), `test_process.py`, `test_process_vtune.py`
- `scripts/` build, plans, the measurement run, VTune run (administrator), processing, plots
- `data/raw/` `b2_20261211T161939Z/` (the sweep, with `meta.txt`), `vt_20261211T191122Z/` (VTune, E7)
- `data/processed/` processed tables and verdicts
- `plots/` figures used by the report
- `reports/` REPORT, IMPLEMENTATION, RESULTS_TABLES (generated), HYPOTHESES, AI-USE, REQUIREMENTS_AUDIT
- `OVERVIEW.md` the plan approved before any code; `env.txt` the environment capture

## Reproduce (Git Bash with MSYS2 gcc and Python 3; Intel VTune for counters)
```bash
bash scripts/build.sh              # build/a4bench, build/test_a4
bash tests/run_tests.sh            # every check, the 5 mutants; on Linux also ThreadSanitizer and Helgrind
bash tests/run_tests.sh --quick    # without mutants and race detectors
bash scripts/run_batch2.sh         # the sweep: AC power, machine idle, about 7 minutes -> data/raw/b2_<time>/
bash scripts/run_vtune.sh          # ADMIN Git Bash only: E7 counters (or tools/run_vtune_all.sh from the repository root)
python scripts/process.py data/raw/b2_20261211T161939Z data/processed
python scripts/process_vtune.py data/raw/vt_20261211T191122Z data/processed
python scripts/plots.py data/processed plots
python ../tools/results_tables.py .  # reports/RESULTS_TABLES.md
python tests/test_process.py data/raw/b2_20261211T161939Z data/processed
python tests/test_process_vtune.py data/raw/vt_20261211T191122Z data/processed
```
The VTune progress logs (`*.vtune.log`) of the counter run stayed on the
laptop; no number is taken from them.
