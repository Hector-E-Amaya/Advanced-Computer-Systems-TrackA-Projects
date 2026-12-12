# A2: development log

The chronological record of the work, written as it happened and moved
here from [AI-USE.md](AI-USE.md) so that the note itself stays short, as
in the template. Section numbers in it have been updated to the current
REPORT where they point to it.

The record below was written as the work happened. Section numbers in it
have been updated to the current REPORT. The complete history is in the
git log (the last commit before the submission formatting is 4ad39d6).

### What the AI did, and how it was checked

#### Batch 1: kernels and tests (2026-12-11)

- Wrote `src/` (platform layer from A1's verified Windows code, matrices and
  FP64 check, scalar and AVX2 kernels, pinned pool, job dispatch, runner)
  and `tests/test_a2.c`. Linux container: 33/33 checks pass; each mutant
  (ROWPTR_OFF, DROP_REMAINDER, THREAD_GAP, NO_AFFINITY) makes 5-19 checks
  fail.
- **B1-1 (AI bug, found by the smoke run).** The first runner set the calls
  per repetition from one calibration call. For short calls that one call
  was slow (start-up), so the count was too low: `bw_read` repetitions ran
  26 ms against a 50 ms minimum (`min_time_ok` = 0 on every row). Fixed:
  calibration doubles a batch of calls until it lasts a quarter of the
  minimum, then aims at 1.5 x the minimum.
- **T-1 (AI test bug, found on the laptop by the remote session).** The
  append check in `run_tests.sh` compared the rows added by one run with
  the rows written by another run of the same point. Under the spread rule
  a run writes 3 or 6 rows, so the check failed at random (3 of 8 trials
  on the laptop; run_tests 18/19), although every append kept one header
  and added a complete block. Fixed: the rows the append added must form
  one complete block that obeys the spread rule (checked with the same
  `csvck`), under the one header. Nothing was committed or measured with
  the faulty check.

#### Batch 2: measurement run and correction gate (2026-12-11)

- Run `data/raw/b2_20261211T130356Z` (commit 916fdab, seed 2002): tune 22,
  main 207, refine 50 points in about 9 minutes, started by the AI through
  the remote session while the laptop was otherwise idle (the session's own
  load is a stated caveat). Gate checks on every row: 0 migrated, 0 below
  the minimum time, every point validated (max err/bound 0.99 <= 1), plan
  lines and CSV points match one to one, the refine plan is reproduced
  from main.csv.
- **G2-1 (gate finding: load episodes).** Dense time should not depend on
  the density of the matrix it is fed (E3 feeds the same shapes). Within
  each dense series, the 38 points with at least one unflagged repetition
  sit at 1.00 +- 0.03 of the series median (max 1.12); the 12 points whose
  repetitions were *all* busy-flagged sit at 1.29 +- 0.21 (max 1.60, e.g.
  4 threads, 2048, N = 64 at 50%: 1.60). The slowdowns come in whole
  groups (one input's points run back to back), so they are background
  load episodes during those groups, not density. Left in, they would
  have made H5 (dense time flat across density, max/min 1.63) and the
  4-thread d* values measure the laptop's background, not the kernels.
  44 of 207 main points (and 0 of 50 refine points) are load-hit.
  Rule fixed before the rerun, without looking at any rerun result:
  every load-hit point (all repetitions flagged) is measured once more
  with the same plan line, seed and code (`scripts/rerun_flagged.sh`,
  after the same quiet-machine check); the rerun replaces the original
  point whatever it shows; both are kept in `g2_rerun.csv`; R5 is applied
  again to the merged medians and any new refinement lines are run
  (`refine2`). A point flagged again in the rerun stays in and is named
  in the report; the unflagged-only verdicts (R7) remain the check on
  load sensitivity. Tests: `test_make_plans.py` (rerun and refine2 plans)
  and `test_process.py` (replacement only of all-flagged points, refusal
  of a rerun that covers other points); the full path ran in the
  container on a copy of the run.
- G2-1 result (`data/processed/g2_rerun.csv`): the rerun ran 0.91x the
  original median time (0.45-1.02x); 2 of the 44 points were all-flagged
  again, among them the dense point (4 threads, N = 64, 0.1%) that alone
  makes H5 fail. Under the rule fixed before the rerun it stays in, and
  the report says so (section 4.1). refine2 added the bracket 0.2-0.5 for
  4 threads, N = 64.
- **G2-2 (gate finding: short repetitions).** One refine2 point (dense,
  4 threads, N = 64, d = 42.9%) has 11 of 14 repetitions at 85-99 ms,
  below the 100 ms minimum: its calibration ran during a slow interval,
  so the call count came out low. Kept and reported (`checks.csv`, report
  section 1): the timer resolves 100 ns, and the 100 ms minimum exists for
  the busy logger's 15.6 ms tick. `process.py` now writes `checks.csv`
  with the run-level checks per stage, so these numbers trace to a file.

#### Batch 3: analysis and report (2026-12-11)

- `scripts/process.py` and `scripts/plots.py`; `tests/test_process.py`
  reprocesses the raw data twice and compares the bytes with the committed
  `data/processed/` (10/10 in the container; CRLF and LF raw files give the
  same output).
- **P-1 (AI plot error, caught when reviewing the figure).** The first
  roofline plot drew only the DRAM roof and plotted low-density SpMM
  points above it as ordinary points, which reads as kernels beating
  their roof. H8 said such points would be reported as a traffic-model
  problem, not plotted above the roof. Fixed: the measured L3 and L2 read
  roofs are drawn at 1 thread, points above the DRAM roof are hollow and
  labelled "inputs in cache", and the 4-thread panel says that no cache
  roof was measured. Every hollow 1-thread point is under the L2 roof.
- **Finding the AI did not expect (report 4.2).** At 100% density the
  three E4 structures are the same full matrix, yet power-law took 1.39x
  as long as uniform, with the unflagged median the same. This is a
  cross-group run-condition effect that the busy logger does not see; the
  report uses it to limit what E4 can claim instead of explaining it away.
- Report claims were checked number by number against the processed
  CSVs before commit; corrections made in that pass: the tile-tuning
  gain (4%, first written as 8%), the count of power-law densities below
  0.85x (5, first written as 4), the 4096 payback range (0.35, first
  written as 0.36), and the roofline statement (under the L2 roof, not
  all under the L3 roof).

### Closing audit (2026-12-11)

Hector asked for an audit of the hypotheses, the tests and the analysis.
Method: a separate script (csv module and medians only, not
`process.py`) recomputed from `data/raw/b2_20261211T130356Z/` the G2-1
replacement (44 all-flagged points, the same 44 in `rerun.csv`), every
roof, the E2 speedups, every d* with its bracket, H5's max/min per
series, and the run-level checks per stage. Every number in the report
prose was compared with that recomputation or with the processed CSVs
(E4-E8, `e6_roofline.csv`, `g2_rerun.csv`), including the roofline
statements about hollow points. All of them matched to the printed
precision except:

| # | Finding | Fix |
| --- | --- | --- |
| A-1 | Report 7.1 (then 4.6) said width 32 was the slowest at N = 512 "(0.97 of width 8's time)". That has the ratio backwards: width 32 takes 2.296 ms and width 8 takes 2.234 ms, so width 32 takes 1.03 times width 8's time. The verdict table ("8/32 time 0.97") and the verdict were right. | Reworded with both directions stated. |
| A-2 | Report 3 (then 4.1) said "SMT adds 13-25%" for sparse in general. That holds for the SIMD SpMM only; the scalar SpMM gains 1-7%. | The kernel is now named. Section 11 (then 8) already said "SIMD SpMM". |
| A-3 | PDF common requirement 3 names "frequency/governor". The environment table had no frequency row; R8 and the limitations covered it. | Row added to report 1: Balanced plan, turbo hidden, not measured, efficiency against peak_fma at the same thread count. |
| A-4 | Found during A4 testing: the mutant loop in `tests/run_tests.sh` built its message with `$(grep -c FAIL ...)` and then passed `$?`, which bash had already set to grep's status. The check therefore meant "the output has a FAIL line", not "the mutant exited non-zero". Every recorded mutant result still holds (each had failing checks, which is the stricter test), but the code did not do what it said. | Status saved before the message; caught now means exit non-zero and at least one FAIL line. Suite rerun in the cloud: all mutants caught. |

PDF requirements map, checked: square and rectangular sizes, densities
0.1-50% plus 100%, threads 1-8, row- and column-major B, dense tiling
and SpMM tile width (E7), scalar and SIMD single-thread baselines,
SIMD-only, threads-only and combined effects (E2), the cross-over plot
with d* (E3), working-set sweep (E5), roofline with measured roofs (E6),
the AI-resilience case (report 8.1), conversion amortization (E8),
limitations and recommendations (report 10, 11). The requirement-by-requirement judgement (Hector: does the work answer what is asked?) is in `reports/REQUIREMENTS_AUDIT.md`. Nothing is off-target. C's layout is not varied (the PDF says "where helpful").

#### Final review pass (2026-12-11, after the counters)

Every decimal number in the report prose was traced to `data/processed/`
again, with a script that looks for each value, to its printed precision,
in the processed CSVs. Each was found, is plain arithmetic on them (stated
as such), or is a section number or tool version. No change was needed.
The requirements audit was reread against the PDF; its judgements stand.

#### Final review, second pass (2026-12-11, scripts and tests)

Every script and test was read against the PDF (the map is in
REQUIREMENTS_AUDIT, "Scripts and tests"), the C sources were compiled with
`-fanalyzer`, and the Python and shell scripts were linted (pyflakes,
shellcheck).

| # | Finding | Fix |
| --- | --- | --- |
| F-1 | `a2bench.c` did not check six `malloc` calls that hold the runner's bookkeeping (not the measured matrices, which were checked). No run hit them. `scripts/process.py` imported `defaultdict` without using it. | `xmalloc`, which stops with "out of memory"; the import removed. Suite 20/20 on Linux; `test_process.py` still reproduces `data/processed/` byte for byte. The remaining `-fanalyzer` reports are false positives (an index after a checked bound, a shuffle) or leaks in test programs that exit; shellcheck reports only intended patterns. |
