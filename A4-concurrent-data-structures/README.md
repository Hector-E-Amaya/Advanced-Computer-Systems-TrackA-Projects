# A4: Concurrent data structures and memory coherence

Cover page and rubric map (to be completed with the report). Start with
[OVERVIEW.md](OVERVIEW.md) and [reports/HYPOTHESES.md](reports/HYPOTHESES.md).

## Build and test

    bash scripts/build.sh              # build/a4bench, build/test_a4
    bash tests/run_tests.sh            # all checks, mutants, TSan on Linux
    bash tests/run_tests.sh --quick    # without mutants and TSan

## Measure

    bash scripts/run_batch2.sh         # Git Bash on the laptop, AC power, no admin
