# Project A1: Implementation, correctness and run checks

This file holds the process detail behind the report
([REPORT.md](REPORT.md)): the correctness checks on the benchmarks, and
how interference from the rest of Windows was tested (rule 9). The report
itself is organized by the PDF's required structure: each mechanism, the
interaction, and the AI-resilience checkpoint.

## Correctness checks (PDF common requirement 4)


- `tests/run_tests.sh` on the laptop (30 of 30 in its quick mode after the last change), including topology against env.txt, pinning read-back, page-by-page large-page verification, CSV invariants and seed determinism. 36 portable checks of the chase layouts and kernels (`tests/test_chase.c`).
- 7 deliberate bugs (mutants), each caught by its test: power-of-two stride, two-cycle chase, wrong sibling, no affinity, silent 4 KiB fallback, missing co-runner, and the merged FMA chains of B1-11.
- Every raw row passed the gate: no migration, minimum time met, co-run overlap confirmed, expected counts and seeds.
- VTune counters were checked against first principles before use ([DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md), "Batch 2: run and correction gate"). For example, fma_tp now retires about 13 instructions per 5.4 cycles (IPC 2.33).
- `tests/test_process.sh` regenerates every processed CSV from raw data and compares the bytes.

## Interference from the rest of Windows (rule 9)


Source: `data/processed/rule9_busy.csv`, `rule9_rerun.csv`.

This laptop idles at 15-22% total CPU, so rule 9's 10% threshold flags many repetitions: 217 of the 935 timed repetitions in the main run (sum of `n_busy_flagged` in `rule9_busy.csv`; the 33 excluded pre-fix H1 rows are not counted). The extension run started right after test runs (load 27/19/24%), so 416 of its 429 repetitions are flagged.

Rule 9 says to rerun a point only where the flag moves the value. The value is the median, so:

- 60 points have a spread under 5%, so no subset of their repetitions can move the median by 5%.
- 33 points have enough unflagged repetitions, and dropping the flagged ones moves the median by less than 5%.
- In the main run and the H1 rerun, 5 points could not be tested (fewer than 3 unflagged repetitions) or moved. They were rerun together with their partner points (9 points in `rule9_rerun.csv`), and 6 of the 9 reran within 5% of the original.
- The three that changed:
  - Two packed controls (N = 256 and 512) were 9.5% and 6.5% high in the original, inflated by interference. The rerun values (1.38 ns) match every other control in the L1d range.
  - H1 other-core went from 1.566 to 1.666 ns. Within the rerun, S_other is 1.666 / 1.524 = 1.09, still at or below 1.15.
- No verdict changes.
- The extension run itself (the H7 extension, the allocation repeats of REPORT section 3.3, and the reruns above) was not rerun: 17 of its 39 points have fewer than 3 unflagged repetitions, so rule 9 is not met for them. (An earlier version of this section said that every untestable point was rerun. The closing audit found that this was wrong; AI-USE A-1.) The conclusions drawn from them are still bounded. The largest effect of the flag on any testable point is 7.5% (the E2a N = 512 control). The H7 knee is a 140% step (1.38 to 3.31 ns). The REPORT 3.3 discrepancy is a factor of 3, and it also appears in the tested interaction-run point (5.59 ns, not moved). So background load cannot have produced either conclusion, but the individual values from that run carry this caveat.
