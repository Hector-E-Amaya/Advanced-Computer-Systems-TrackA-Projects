# AI-use note

## Tools
- **Claude Code** (Anthropic, Claude Opus 5.5) in cloud sessions with this
  repository and a Linux shell: it wrote the code, tests, scripts and
  drafts, built and tested them in the container (gcc 13), and committed
  after each verified batch. On the laptop it worked through a Remote
  Control session that could build, test and run the measurements but
  never commit.
- gcc 16.2 (MSYS2) and Python 3 on the laptop. No VTune run for A2 (R8;
  REPORT section 10).

## What the AI generated
- All source (`src/`: the platform layer reused from A1, matrices and the
  FP64 check, the scalar and AVX2 kernels, the pinned pool, the runner),
  all tests (`tests/`, with the 4 mutants) and scripts (`scripts/`: plans,
  the measurement run, the flagged-point rerun, processing, plots).
- The plots, and the drafts of OVERVIEW, HYPOTHESES, the REPORT, the
  requirements audit and this note.

The work ran in batches. Every batch passed a correction gate before it
was committed: line-by-line review, a regression test for each bug,
failure-path tests, a check of every raw row, a value review of the data,
and a check that every number in the text traces to `data/processed/`.
Findings are numbered by the step that found them (B1/T: Batch 1, G2:
the measurement gate, P: plots, A-: the closing audit). The full record
is the development log at the end of this note.

## Student review contributions

| # | Date | Decision (student) |
| --- | --- | --- |
| D1 | 2026-12-11 | A2 overview approved (FP32, AVX2 + FMA, own pinned pool, CSR SpMM, no GPU bonus), with the seven adjustments below applied before implementation. Hector's assessment: the scope covers the assignment and is, if anything, slightly over-engineered; his main concern is measurement quality. No more kernels or experiments unless the results need them. |
| D2 | 2026-12-11 | Proceed through A2, then A3 and A4, without waiting for input, keeping every established standard; push after a passing gate. |
| D3 | 2026-12-11 | Format the final submission like the student's earlier class project: README cover page, REPORT in rubric order, generated RESULTS_TABLES, this note. |

| # | Concern | Verdict | Outcome |
| --- | --- | --- | --- |
| 1 | Disable and verify auto-vectorization for the scalar kernels. | Valid, and already planned: `scripts/build.sh` compiles `scalar.c` with `-fno-tree-vectorize -fno-tree-slp-vectorize`. Checked now: gcc 13 at -O3 *without* those flags emits 14 packed instructions in `scalar.c`, with them 0 (8 scalar `ss` instructions, which are one lane). At -O2 gcc 13 emitted none even without the flags, so the flags alone would have looked fine on a compiler that does not vectorize anyway; the check has to show it can fail. | `tests/run_tests.sh` greps the generated code of `scalar.c` (same flags as the build) for packed float arithmetic and must find none; a negative control builds it at -O3 without the flags and must find some. Runs on the laptop's gcc 16, which is the compiler that matters. |
| 2 | Clearly distinguish estimated memory traffic from measured bandwidth in the roofline. | Valid. The overview said intensity would be "computed from bytes moved", which reads as measured; it is a model. | Roofs are measured in the same run (`peak_fma`, `bw_read`, `bw_triad`). Each kernel's arithmetic intensity is labelled as a model: compulsory traffic (each matrix once) as an upper bound on intensity, plus a stated reuse model for B. The report never calls a model number "measured". Measured DRAM traffic would need VTune (an elevated step), so it is not planned; stated as a limitation. |
| 3 | Fair timing boundaries and equivalent inputs across dense and sparse kernels. | Valid; checked against the code, mostly already true. Same input: dense A is `csr_to_dense` of the same seeded CSR, B is the same seeded matrix, C the same buffer. Same boundary: every multiply kernel writes all of C inside the timed call; input generation, pool start-up and scratch allocation are outside it. Two choices had to be stated: `gemm_simd` packs A and B inside the timed call (as a BLAS does, so it is part of its cost), and the CSR conversion is not in the SpMM time (it is timed on its own in E8, with its allocation). | Written into HYPOTHESES.md (rules) and the report's method section. |
| 4 | Include a 100% density case and refine measurements around any crossover. | Valid. The overview's grid stopped at 50%. | Density grid now ends at 100%. Refinement is pre-registered: after the coarse grid, a script finds the two bracketing densities for each crossover and adds 5 log-spaced points between them, run in the same sitting with the same seed. The rule is committed before any data. |
| 5 | Establish correctness tolerances and kernel tuning procedures before measurement. | Tolerance: already fixed, and implemented: every result is checked against an FP64 reference with the rigorous bound gamma(t) times the sum of absolute products (t products per entry), err/bound must be <= 1, and the runner checks every point before timing it and stops the sweep if one fails. Tuning: valid gap, the overview had no procedure. | Tuning stage first (E7): pre-registered candidate tiles (dense) and widths (SpMM) at fixed sizes, winner = lowest median, fixed for the rest of the sweep and recorded. |
| 6 | Estimate total sweep runtime and avoid unnecessary combinations. | Valid. | The runner gets a dry-run that prints the estimated time per experiment before anything runs. Cuts: the naive scalar kernels only at small sizes, the column-major kernels only in E7, 8 threads only in E2. Target under about an hour. |
| 7 | The AI-resilience checkpoint must be an actual observed failure, not a predetermined conclusion. | Valid. The overview named which designs would lose before any run. The PDF's A2 checkpoint is a measured case: "an apparently optimized implementation loses due to layout, memory bandwidth, sparsity structure, or conversion overhead". (In the first reply to this concern the AI said the checkpoint would come from the bug log, e.g. B1-1; that mixed up the checkpoint with the AI-use note and was wrong.) | Each candidate is a hypothesis with a falsifier in HYPOTHESES.md (column-major B with gathers vs row-major; the widest SpMM tile at small N; 8 threads with SMT vs 4; SpMM at high density and with its conversion). The report shows only the case(s) the data actually show, and says so if a candidate did not lose. AI bugs (B1-1, ...) stay in this log, separately. |
| 8 | "an hour is that really necessary, there has got be a more effecient way of doing it while maintaining the quality" | Valid, and the AI was wrong: "about an hour" was quoted before the sweep was costed. Costed point by point it was about 280 points x ~4.5 s = 21-25 min at 11 repetitions of >= 200 ms. | Cut by arithmetic: 7 repetitions of >= 100 ms (calls sized to 1.5x, so ~150 ms each; the timer resolves 100 ns and the busy logger's 15.6 ms tick is still < 11% of a repetition); thread counts 1 and 4 only, with 2 and 8 only in E2; structures only at the 2048 size and 4 threads; the naive kernel only up to n = 1024; 4096 only at 4 threads; crossover refinement only where a sign change is found. About 200 points x ~1.4 s + the few slow points: target about 10 minutes, printed by the runner's dry-run before it starts. Quality check kept: if the median of a point's 7 repetitions has a spread (max-min)/median above 10%, that point is rerun once automatically. |
| 9 | Every audit must check that the work "actually relates to what is being asked for", not only that it is correct. | Valid. | [REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md) quotes every A2 requirement and rubric item with its evidence and a judgement. |
| 10 | "for the report you had a section of implementation and correctness. where in the previous project the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (raised after formatting all four projects) | Valid. The report opened with an implementation and correctness section and grouped the experiments under rubric headings instead of the PDF's required experiments. | REPORT sections now follow the PDF's required experiments in order: correctness and single-thread baselines (2), SIMD and threading speedup (3), break-even (4), working set (5), roofline (6), layout, tiling and conversion (7), AI-resilience checkpoint (8). Each opens with the expected trend from HYPOTHESES.md. Kernel and test detail moved to [IMPLEMENTATION.md](IMPLEMENTATION.md). Section 2 adds a single-thread baseline table whose values come from `e2_speedup.csv`; no measured number changed. |

Concerns 1-8 were raised on the overview, before any code was run, and
each changed the plan: the scalar baseline check with a negative control
(1), models labelled as models in the roofline (2), the 100% density
case and pre-registered refinement around d\* (4), tuning before
measuring (5), a costed sweep of about 10 minutes (6, 8), and an
AI-resilience case taken only from what the data show (7).

## Caught by the AI's own testing and review

Each row is detailed in the development log.

| # | Finding | Fix |
| --- | --- | --- |
| B1-1 | Calls per repetition were calibrated from one (slow, start-up) call: `bw_read` repetitions ran 26 ms against a 50 ms minimum | Calibration doubles a batch of calls until it lasts a quarter of the minimum, then aims at 1.5x the minimum |
| T-1 | The append check compared rows from two different runs, so it failed at random (3 of 8 trials on the laptop) on correct code | The appended rows must form one complete block under one header |
| G2-1 | 44 of 207 main points had every repetition busy-flagged. In the dense series, whose time should not depend on density, the 12 such points ran 1.29 +- 0.21 of the series median against 1.00 +- 0.03 for the others | Every such point rerun once under a rule fixed before the rerun; both kept in `g2_rerun.csv`; 2 of 44 flagged again and named in REPORT 4.1 |
| G2-2 | One refine2 point has 11 repetitions at 85-99 ms, under the 100 ms minimum | Kept and reported (`checks.csv`, REPORT 1) |
| P-1 | The first roofline drew only the DRAM roof, so low-density SpMM points seemed to beat their roof | L3 and L2 roofs drawn; points above the DRAM roof hollow and labelled |
| E4 | Not a bug: identical full matrices took 1.39x as long in the power-law group | Reported as a run-condition effect that limits what E4 can claim (REPORT 4.2) |
| A-1 to A-4 | Closing audit: width 32's ratio written backwards; an SMT gain stated for both SpMM kernels; no frequency row; the mutant check read grep's `$?` | Each corrected; the mutant suite rerun |
| F-1 | Final review: six bookkeeping `malloc` calls in `a2bench.c` were unchecked, and `process.py` imported a module it never used | `xmalloc` (stops with "out of memory"); import removed. Suite 20/20; reprocessing still byte-identical |

Before the first commit of the report, four more numbers were corrected
in the number-by-number check (development log, Batch 3).

## AI errors caught and retracted

| # | Claim | What the evidence showed | Correction |
| --- | --- | --- | --- |
| W1 | The full sweep needs "about an hour" (overview) | Costed point by point it was 21-25 minutes at the planned settings | Concern 8: the sweep was cut by arithmetic to about 10 minutes, keeping the spread rule |
| W2 | The AI-resilience checkpoint would come from the bug log (first reply to concern 7) | That mixed up the PDF's measured checkpoint with the AI-use note | Checkpoint taken only from cases the data show (REPORT 8.1) |
| W3 | Roofline points above the DRAM roof could be drawn as ordinary points (P-1) | It reads as kernels beating their roof | Cache roofs and hollow points |

## Rejected data
- No row was deleted. The 44 load-hit points of the main run (G2-1) are
  replaced by their rerun under the rule fixed before it; the originals
  stay in `data/raw/` and side by side in
  [`g2_rerun.csv`](../data/processed/g2_rerun.csv).

## Independent checks
- A separate script (csv module and medians only, not `process.py`)
  recomputed from the raw data the G2-1 replacement, every roof, the E2
  speedups, every d\* with its bracket, H5's max/min per series and the
  run-level checks (closing audit).
- `tests/test_process.py` regenerates `data/processed/` and
  `reports/RESULTS_TABLES.md` and compares the bytes.
- Every decimal number in the REPORT prose was traced to
  `data/processed/` (final review).

## Development log (chronological)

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
