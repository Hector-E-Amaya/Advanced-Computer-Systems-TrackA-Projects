# A1: Advanced OS and CPU Feature Exploration

Cover page and rubric map. Start with the report.

| Rubric item (PDF) | Where |
| --- | --- |
| Report: two mechanisms (SMT interference, large pages) and their interaction, results tied to OS/CPU principles | [reports/A1_REPORT.md](reports/A1_REPORT.md) |
| Question, hypothesis, design, controls, metrics, expected failure mode per mechanism (stated before measuring) | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) |
| Environment (hardware, OS, compiler, flags, SMT, pinning, power plan) | [env.txt](env.txt), report section 2, each run's `meta.txt` |
| Counters (VTune) | [data/processed/vtune.csv](data/processed/vtune.csv), report 4.1, 4.2; per-thread H13 counters [data/processed/h13_threads.csv](data/processed/h13_threads.csv), report 4.7 |
| Correctness checks, randomized tests, invariants, mutants | [tests/](tests/), report section 5 |
| Negative / failure cases | report 4.3 (STLB knee not reproducible), 4.6 (large pages barely help in DRAM), 4.7 (H12 metric, H13) |
| AI-use note and AI-resilience checkpoint (corrected benchmark pitfall) | [reports/AI-USE.md](reports/AI-USE.md) (B1-11), report section 6 |
| Benchmark source (runner, chase, kernels, Windows layer, large-page holder) | [src/](src/) |
| Run plans (every measured point, with seeds in the run scripts) | [plans/](plans/) |
| Raw data (never edited) | [data/raw/](data/raw/) |
| Processed data and verdicts | [data/processed/](data/processed/) (from `scripts/process.py`) |
| Plots | [plots/](plots/) (from `scripts/plots.py`) |
| Closing audit: every PDF requirement and rubric item quoted with its evidence and a judgement (answered / partial / missing) | [reports/REQUIREMENTS_AUDIT.md](reports/REQUIREMENTS_AUDIT.md); correctness findings in [reports/AI-USE.md](reports/AI-USE.md), "Closing audit" |

## Reproduce the environment capture

From the repo root in Git Bash:

    tools/test_capture_env.sh
    tools/capture_env.sh A1-os-cpu-features

## Build and test the benchmark

From this folder in Git Bash (MSYS2 gcc on PATH; "Lock pages in memory"
granted, see the root README):

    tests/run_tests.sh

It builds everything into `build/` (ignored by git), runs `test_chase`,
`test_win` and the `a1bench` smoke tests, then builds six deliberate bugs
and checks that each one is caught. `tests/run_tests.sh --quick` reruns only
the runner and large-page checks. `a1bench` with no arguments prints its
usage; `src/a1bench.c` documents every option.

Large pages (one-time setup). Windows on this 8 GB laptop cannot supply
2 MiB pages a few minutes after boot, so a small holder grabs them at boot:

    bash scripts/build.sh            # Git Bash: builds build/lp_holder.exe
    # elevated PowerShell (Run as administrator), from this folder:
    powershell -ExecutionPolicy Bypass -File scripts\install_lp_holder.ps1
    # restart; then C:\ProgramData\A1LargePagePool\status.txt should start with OK

`-Remove` on the same script undoes it and frees the memory.

Measurements run as one `a1bench sweep --plan FILE` per experiment: one
process grabs a single verified large-page pool at start-up and reuses it for
every group, so a sweep needs at most one fresh restart beforehand (Windows
fragments the 8 GB of RAM over time and then refuses 2 MiB pages, error 1450).

## Run the measurements (Batch 2)

Laptop plugged in and left alone for about 20 minutes. From the repo root
in Git Bash started with "Run as administrator" (VTune needs it):

    bash A1-os-cpu-features/scripts/run_batch2.sh && bash A1-os-cpu-features/scripts/run_vtune.sh

`run_batch2.sh` refuses to start on battery, without the large-page pool,
with modified tracked files, or during a start-up burst (total CPU load 30% or more; it retries for up to
10 minutes, then stops with an error). Data lands
in new folders `data/raw/b2_<time>/` and `data/raw/vt_<time>/`, each with a
`meta.txt`.

H1 rerun after the `fma_tp` fix (AI-USE B1-11), a few minutes, same
elevated Git Bash:

    bash A1-os-cpu-features/tests/run_tests.sh --quick && bash A1-os-cpu-features/scripts/run_batch2.sh --plans m1_h1_rerun && bash A1-os-cpu-features/scripts/run_vtune.sh --only R10_fma_tp

H13 counters (per thread), elevated, from the repository root; this
also runs A4's E7 counters:

    bash tools/run_vtune_all.sh

## Process the data and draw the plots (Batch 3)

Python 3.8 or newer, standard library only for processing; matplotlib for plots:

    python A1-os-cpu-features/scripts/process.py
    python A1-os-cpu-features/scripts/plots.py
    bash A1-os-cpu-features/tests/test_process.sh

`process.py` rewrites `data/processed/` from `data/raw/` and prints every
verdict; `test_process.sh` checks that the committed processed files come
back byte for byte. The Batch 3 extra measurements (H7 extension, rule 9
reruns, allocation repeats, H8 late in a session) were run with

    bash A1-os-cpu-features/scripts/run_batch2.sh --plans e2a_2m_ext,rule9_rerun,e2a_repeat --h8
