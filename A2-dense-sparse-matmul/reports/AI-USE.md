# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote code, built and tested it in the
  container (gcc 13), and committed after each verified batch. On the
  laptop it worked through a Remote Control session that could build, test
  and run the measurements but never commit.
- gcc 16.2 (MSYS2 UCRT64), Python 3.14, git and Git Bash on the laptop. No
  VTune run for A2 (R8; REPORT section 10).

## What the AI generated
- All source (`src/`): the platform layer reused from A1, the matrices and
  the FP64 check, the scalar and AVX2 kernels, the pinned pool, the runner,
  and the tests with their 4 mutants.
- All scripts (`scripts/`): environment capture, build, test, plans, the
  measurement run, the flagged-point rerun, processing, plots and results
  tables.
- The plots, and the drafts of HYPOTHESES and the REPORT.

The work ran in batches the student approved. Every batch passed a
correction gate before it was committed: line-by-line review, a regression
test for each bug, failure-path tests, a check of every raw row, a value
review of the data, and a check that every number in the text traces to
`data/processed/`.

## Student review contributions
The student's decisions and his concerns about the tests and measurements,
with what checking showed. The REPORT's catalog (section 8.2) cites them
as "concern N". Concerns 1-8 were raised on the plan, before any code ran,
and each changed it.

| # | Decision | Effect |
|---|---|---|
| D1 | FP32, AVX2 + FMA, own pinned pool, CSR SpMM, no BLAS | the PDF's four cells (scalar, SIMD, threads, SIMD + threads) for both families |
| D2 | "My primary concern is measurement quality"; no more kernels or experiments unless the results need them | the effort went into checks and the rerun rule, not more kernels |

| # | Concern (student) | Verdict after checking | Outcome |
|---|---|---|---|
| 1 | **Disable and verify auto-vectorization in the scalar baselines** | valid; the flags alone proved nothing | gcc 13 -O2 did not vectorize even without the flags, so the check must be able to fail: `scripts/test.sh` finds no packed float instructions in the scalar code, and a negative control (-O3 without the flags) must find some |
| 2 | Separate estimated memory traffic from measured bandwidth in the roofline | valid: "computed from bytes moved" read as measured | roofs measured in the same run; every intensity labelled as a model (rule R9); measured DRAM traffic stated as a limitation |
| 3 | Fair timing boundaries and the same inputs for dense and sparse | valid; mostly already true | same seeded matrices for every kernel; packing inside the timed call for `gemm_simd`, conversion timed on its own (E8); both stated in HYPOTHESES |
| 4 | Include 100% density and refine around any crossover | valid: the grid stopped at 50% | grid to 100%; refinement around d\* pre-registered (5 log-spaced points between the bracketing densities) |
| 5 | Fix the correctness tolerance and the tuning procedure before measuring | tolerance already fixed (FP64 reference, err/bound <= 1, checked before timing); tuning was a gap | tuning stage E7 first: candidates pre-registered, lowest median wins, fixed for the sweep |
| 6 | Estimate total runtime and cut needless combinations | valid | dry-run prints the estimate before anything runs |
| 7 | **The AI-resilience checkpoint must be an observed failure, not a predetermined conclusion** | **valid; the AI's first reply was wrong** (W2) | each candidate is a hypothesis with a falsifier; the report shows only what the data show (REPORT 8.1) |
| 8 | **"an hour is that really necessary"** | **valid; the AI's estimate was wrong** (W1) | costed point by point: 7 repetitions of >= 100 ms, fewer thread counts outside E2, about 10 minutes; a point with spread above 10% is rerun once |
| 9 | Does every script and test relate to what the PDF asks? | valid | every script and test mapped to its requirement; the frequency row was missing (A-3) |
| 10 | Can the partial item (C's layout not varied) be closed? | judged not needed | the PDF says "where helpful", and every kernel writes C one row at a time; stated in REPORT section 10 |

## Caught by the AI's own testing and review
- calls per repetition were calibrated from one slow start-up call, so
  `bw_read` repetitions ran 26 ms against a 50 ms minimum (B1-1);
- the append check compared rows from two different runs and failed at
  random on correct code (T-1);
- 44 of 207 main points had every repetition busy-flagged; in the dense
  series those ran 1.29 +- 0.21 of the series median against 1.00 +- 0.03
  (G2-1). All 44 were rerun under a rule fixed before the rerun, both
  kept in `g2_rerun.csv`;
- one refine2 point has 11 repetitions at 85-99 ms, under the 100 ms
  minimum; kept and reported (G2-2);
- the first roofline drew only the DRAM roof, so low-density SpMM points
  seemed to beat it (P-1);
- identical full matrices took 1.39x as long in the power-law group: a
  run-condition effect that limits what E4 can claim (REPORT 4.2);
- closing audit: width 32's ratio written backwards (A-1), an SMT gain
  stated for both SpMM kernels (A-2), no frequency row (A-3), the mutant
  check read grep's `$?` (A-4);
- final review: six unchecked bookkeeping `malloc` calls and an unused
  import (F-1).

**AI errors that were caught and retracted:**
- W1: the sweep needs "about an hour" (concern 8);
- W2: the AI-resilience checkpoint would come from the bug log (concern 7);
- W3: points above the DRAM roof drawn as ordinary points (P-1);
- four numbers in the first report draft, corrected in the
  number-by-number check before commit.

**Rejected data:** no row was deleted. The 44 load-hit points (G2-1) are
replaced by their rerun; the originals stay in `data/raw/` and side by
side in `data/processed/g2_rerun.csv`.

**Independent checks:** a separate script (csv module and medians only)
recomputed the G2-1 replacement, every roof, the E2 speedups, every d\*
with its bracket and the run-level checks from the raw data;
`scripts/test_process.py` regenerates `data/processed/` and
`reports/RESULTS_TABLES.md` byte for byte; every decimal in the REPORT was
traced to `data/processed/`.

The full chronological development log is preserved in the repository's
history at commit 3d8ce57 (`reports/DEVELOPMENT_LOG.md`).
