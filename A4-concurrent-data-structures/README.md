# A4: Concurrent Data Structures and Memory Coherence

Cover page and rubric map. Start with the report:
[reports/A4_REPORT.md](reports/A4_REPORT.md). The plan is in
[OVERVIEW.md](OVERVIEW.md), and the hypotheses, frozen before any data,
are in [reports/HYPOTHESES.md](reports/HYPOTHESES.md).

| Rubric item (PDF, points) | Where |
| --- | --- |
| Correctness and implementation (25): operations correct under concurrency; invariants documented | [src/ht.c](src/ht.c) header (invariants I1-I5, lock order, deadlock avoidance, memory safety), [src/ht.h](src/ht.h); [tests/](tests/) (59 table checks, 5 mutants); the runner's correctness gate after every timed repetition; report section 5 |
| Synchronization comparison (25): coarse baseline plus second strategy with design reasoning | coarse (one global lock) vs. lock striping (1024 stripes), plus reader-writer, unpadded and shared-count variants; report sections 1, 4.1-4.3 |
| Stress/race/false-sharing tests (20) | randomized multi-thread stress vs. a reference and a sequential replay; ThreadSanitizer and Helgrind (Linux); false sharing: padded vs. unpadded counters (E4a) and stripes (E4b); report sections 4.4, 4.5, 5 |
| Experimental rigor (20): thread scaling, counters, repetitions, scripts | 1/2/4/8 threads, pinned; 7-14 interleaved repetitions with the spread rule; background-load flags; [scripts/](scripts/); hardware counters from an elevated VTune run (E7, report 4.9); report section 2 |
| Analysis and insight (25): contention, coherence, Amdahl | report section 4 (Karp-Flatt, coherence hot spots, the two-cluster finding), 6 (a bug AI code could miss), 7 (where a technique does not help) |
| Report and AI-use quality (15) | the report, [plots/](plots/), this README, [reports/AI-USE.md](reports/AI-USE.md) |

| Also | Where |
| --- | --- |
| Environment capture | [env.txt](env.txt) |
| Raw data (never edited), with `meta.txt` | [data/raw/b2_20261211T161939Z/](data/raw/b2_20261211T161939Z/) (sweep), [data/raw/vt_20261211T191122Z/](data/raw/vt_20261211T191122Z/) (VTune, E7) |
| Processed data and verdicts | [data/processed/](data/processed/) (from `scripts/process.py`; `e7_*.csv` from `scripts/process_vtune.py`) |

## Build and test

From this folder in Git Bash (MSYS2 gcc and Python 3 on PATH), or on Linux:

    bash scripts/build.sh              # build/a4bench, build/test_a4
    bash tests/run_tests.sh            # every check, the 5 mutants, and on Linux TSan and Helgrind
    bash tests/run_tests.sh --quick    # without mutants and race detectors

## Run the measurements

Laptop on AC power and left alone for about 7 minutes; no elevation:

    bash scripts/run_batch2.sh

This writes `data/raw/b2_<time>/` (seed 4004, with `meta.txt`, and the R4
rerun of any load-hit point).

## Process and plot

    python scripts/process.py data/raw/b2_20261211T161939Z data/processed
    python scripts/plots.py data/processed plots
    python tests/test_process.py data/raw/b2_20261211T161939Z data/processed

Hardware counters (E7). The measurement needs an elevated Git Bash and
VTune (`bash scripts/run_vtune.sh`, or `tools/run_vtune_all.sh` from the
repository root); processing does not:

    python scripts/process_vtune.py data/raw/vt_20261211T191122Z data/processed
    python tests/test_process_vtune.py data/raw/vt_20261211T191122Z data/processed

The `.vtune.log` files of that run stayed on the laptop; their SHA-256
values are in [reports/AI-USE.md](reports/AI-USE.md) (E7 section).
