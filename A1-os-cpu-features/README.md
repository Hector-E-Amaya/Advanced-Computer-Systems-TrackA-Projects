# A1: Advanced OS and CPU Feature Exploration

Cover page. The rubric-to-file map is filled in as each deliverable lands.

| Deliverable | File |
| --- | --- |
| Environment (hardware, OS, tools, SMT, power plan) | [env.txt](env.txt) |
| Hypotheses, falsifiers and fixed measurement rules (committed before measuring) | [reports/HYPOTHESES.md](reports/HYPOTHESES.md) |
| AI-use note | [reports/AI-USE.md](reports/AI-USE.md) |
| Benchmark source (runner, chase, kernels, Windows layer) | [src/](src/) |
| Correctness tests and mutants | [tests/](tests/) |
| Report | reports/REPORT.md (Batch 3) |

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
