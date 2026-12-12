# Project A1: Advanced OS and CPU Feature Exploration (submission)
ECSE 4320/6320 Advanced Computer Systems, Track A project (100 points).

Two mechanisms and one interaction between them: SMT interference
(microarchitectural behaviour), large pages (memory management), and large
pages x SMT on the shared second-level TLB. Measured with pinned
microbenchmarks (FMA throughput and latency, a DRAM pointer chase, a
streaming read, and a TLB chase with a packed control that cancels cache
effects) on an Intel Core i3-1125G4 (Tiger Lake, 4 cores / 8 threads),
Windows 11 with VBS, gcc 16.2, with Intel VTune for the hardware counters
(Linux `perf`, `taskset` and `numactl` are replaced by their Windows
equivalents, REPORT section 1).

**Report: [reports/REPORT.md](reports/REPORT.md)**

## Deliverables
| Deliverable (PDF) | Where |
|---|---|
| Code, build/run scripts, plotting scripts, raw data, processed data, README | `src/`, `scripts/`, `plans/`, `data/raw/`, `data/processed/`, `scripts/plots.py`, this README |
| Controlled methodology: hardware, OS, compiler, flags, SMT, pinning, frequency, repetitions | REPORT section 1; [data/raw/env.txt](data/raw/env.txt); each run's `meta.txt` |
| Hypothesis-driven experiments; question, design, controlled variables, metrics and expected failure mode per mechanism | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) (committed in 5e3927b, before any measurement); set out per mechanism in REPORT sections 2.1, 3.1 and 4.1, scored in section 6 |
| Correctness and sanity checks | `src/test_chase.c` (36 checks), `src/test_win.c` and the runner checks in `scripts/test.sh`, 7 mutants, a gate on every raw row; REPORT section 1 |
| Perf counters or OS statistics | VTune: [vtune.csv](data/processed/vtune.csv), [h13_threads.csv](data/processed/h13_threads.csv); REPORT sections 1, 3.2, 4.2 |
| Negative / failure case | REPORT sections 3.3 and 3.6; catalog of every case in section 5.2 |
| AI-resilience checkpoint (a plausible but flawed benchmark, corrected) | REPORT section 5.1 (B1-11) |
| AI-use note | [reports/AI-USE.md](reports/AI-USE.md) (includes the student's decisions and his concerns about the tests and results) |
| Plots and tables | `plots/` (5 figures), [reports/RESULTS_TABLES.md](reports/RESULTS_TABLES.md) (every processed CSV, generated) |

## Required experiments and analysis
| PDF item | Plot / evidence | Report |
|---|---|---|
| M1, SMT interference: the same kernel alone, with a busy sibling, and on another core | `plots/m1_slowdown.png`, `m1_slowdown.csv` | section 2.2 |
| M2, large pages: translation cost by TLB level (E2a, 4 KiB vs packed control) | `plots/e2a_tlb.png`, `plots/vtune_h10.png`, `e2a_delta.csv`, `vtune.csv` | sections 3.2, 3.3, 3.4 |
| M2: large-page availability over a session | `h8_large_pages.csv` | section 3.5 |
| M2: realistic working sets, 4 KiB vs 2 MiB pages | `plots/e2b_benefit.png`, `e2b_benefit.csv` | section 3.6 |
| Interaction: how SMT changes the effect of large pages | `plots/interaction.png`, `interaction.csv`, `h13_threads.csv` | section 4.2 |
| Results explained with architecture and OS principles | VTune clock ratios, IPC, walks and STLB hits per load | sections 2.2-4.2 |
| System tools (perf, taskset or OS equivalents) | affinity with read-back, `QueryWorkingSetEx` per page, lock-pages privilege, VTune | sections 1, 2.1, 3.1 |

## Rubric map (100 points)
| Category | Where |
|---|---|
| Technical depth (25) | REPORT sections 2-4 (two mechanisms and one interaction, each with its question, design and hypotheses; 13 hypotheses); HYPOTHESES |
| Experimental rigor (25) | REPORT section 1 (configuration, controls, correctness checks, background load); `data/raw/env.txt`; `scripts/test.sh` |
| Analysis and insight (30) | REPORT sections 2.2, 3.2-3.6 and 4.2, with the counters; four falsified hypotheses explained in section 6 |
| AI-use/reproducibility (10) | REPORT section 5, [reports/AI-USE.md](reports/AI-USE.md); Reproduce below |
| Clarity and presentation (10) | REPORT headline, embedded plots, tables with the source CSV named; limitations in section 7 |

## Layout
- `src/` `chase.c` (pointer-chase layouts and cycle check), `kernels.c` (FMA throughput, FMA latency, streaming read), `plat_win.c` (timer, topology, pinning, verified allocation, per-CPU busy time), `a1bench.c` (plan-driven runner), `lp_holder.c` (boot-time large-page pool), `grant_lock_pages.c` (the one-time privilege grant), `test_chase.c` and `test_win.c` (correctness checks and mutants)
- `plans/` every measured point, one line per comparison group
- `scripts/` environment capture, build, test (whole suite and the 7 mutants), the large-page holder installer, the measurement run, the VTune run (administrator), processing, plots, results tables, `test_process.sh`
- `data/raw/` `env.txt` (environment capture), `b2_20261211T112129Z/` (main run), `b2_20261211T114509Z/` (H1 rerun), `b2_20261211T115059Z/` (extension run), `vt_20261211T112716Z/`, `vt_20261211T114531Z/`, `vt_20261211T191823Z/` (VTune), `archive/` (the failed first capture); each run has a `meta.txt`
- `data/processed/` processed tables and verdicts (`excluded.csv` lists the rows not used)
- `plots/` figures used by the report
- `reports/` REPORT, RESULTS_TABLES (generated), HYPOTHESES, AI-USE

## Reproduce (Git Bash with MSYS2 gcc and Python 3; Intel VTune for counters)
One-time setup: grant "Lock pages in memory", then install the boot-time
large-page holder, because Windows on this 8 GB laptop cannot supply
2 MiB pages a few minutes after boot. From this folder:
```bash
# Git Bash "Run as administrator"; then sign out of Windows and back in (--revoke undoes it)
mkdir -p build && gcc -std=c11 -O2 -Wall -Wextra -Werror -o build/grant_lock_pages.exe src/grant_lock_pages.c -ladvapi32
build/grant_lock_pages.exe --check
build/grant_lock_pages.exe --grant
scripts/capture_env.sh data/raw    # hardware / OS / memory / VBS / tools -> data/raw/env.txt (never overwrites)
bash scripts/build.sh              # build/a1bench, build/lp_holder, tests
# elevated PowerShell, from this folder (-Remove undoes it):
#   powershell -ExecutionPolicy Bypass -File scripts\install_lp_holder.ps1
# restart; C:\ProgramData\A1LargePagePool\status.txt should start with OK
```
Then, from this folder (Git Bash "Run as administrator" for VTune; AC
power, about 20 minutes for the main run):
```bash
bash scripts/test.sh                 # every check and the 7 mutants (--quick: runner and large pages only)
bash scripts/run_batch2.sh           # main run -> data/raw/b2_<time>/
bash scripts/run_vtune.sh            # ADMIN: counters -> data/raw/vt_<time>/
bash scripts/run_batch2.sh --plans m1_h1_rerun                             # H1 after the B1-11 fix
bash scripts/run_vtune.sh --only R10_fma_tp                                # ADMIN
bash scripts/run_batch2.sh --plans e2a_2m_ext,rule9_rerun,e2a_repeat --h8  # extension run
bash scripts/run_vtune.sh --only H13                                       # ADMIN: H13 per-thread counters
python scripts/process.py            # data/raw -> data/processed, prints every verdict
python scripts/plots.py
python scripts/results_tables.py     # reports/RESULTS_TABLES.md
bash scripts/test_process.sh         # processed CSVs and RESULTS_TABLES reproduce byte for byte
```
`run_batch2.sh` refuses to start on battery, without the large-page pool,
with modified tracked files, or during a start-up burst (total CPU load
30% or more for 10 minutes). `a1bench` with no arguments prints its usage;
`src/a1bench.c` documents every option.
