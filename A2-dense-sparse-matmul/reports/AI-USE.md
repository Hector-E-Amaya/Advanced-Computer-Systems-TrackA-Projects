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
is the development log ([DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md)).

## Student review contributions

Hector (the student) set the direction, approved each plan before any
code, and reviewed and validated the work while it ran. This section
records all of it:

- **Decisions:** the choices he made.
- **Concerns:** every concern he raised, with what checking showed. A
  verdict in **bold** marks a case where the AI was wrong.
- **Steps he ran and checked:** the steps he ran on the laptop himself,
  and what he caught while running them.
- **Reviews and audits he ordered:** each one, with what it found.

What the AI's own testing caught is listed in the next section.

### Decisions

| # | Date | Decision (student) |
| --- | --- | --- |
| D1 | 2026-12-11 | A2 overview approved (FP32, AVX2 + FMA, own pinned pool, CSR SpMM, no GPU bonus), with the seven adjustments below applied before implementation. Hector's assessment: the scope covers the assignment and is, if anything, slightly over-engineered; his main concern is measurement quality. No more kernels or experiments unless the results need them. |
| D2 | 2026-12-11 | Proceed through A2, then A3 and A4, without waiting for input, keeping every established standard; push after a passing gate. |
| D3 | 2026-12-11 | Format the final submission like the student's earlier class project: README cover page, REPORT in rubric order, generated RESULTS_TABLES, this note. |

### Concerns raised by the student

| # | Concern | Verdict | Outcome |
| --- | --- | --- | --- |
| 1 | Disable and verify auto-vectorization for the scalar kernels. | Valid, and already planned: `scripts/build.sh` compiles `scalar.c` with `-fno-tree-vectorize -fno-tree-slp-vectorize`. Checked now: gcc 13 at -O3 *without* those flags emits 14 packed instructions in `scalar.c`, with them 0 (8 scalar `ss` instructions, which are one lane). At -O2 gcc 13 emitted none even without the flags, so the flags alone would have looked fine on a compiler that does not vectorize anyway; the check has to show it can fail. | `tests/run_tests.sh` greps the generated code of `scalar.c` (same flags as the build) for packed float arithmetic and must find none; a negative control builds it at -O3 without the flags and must find some. Runs on the laptop's gcc 16, which is the compiler that matters. |
| 2 | Clearly distinguish estimated memory traffic from measured bandwidth in the roofline. | Valid. The overview said intensity would be "computed from bytes moved", which reads as measured; it is a model. | Roofs are measured in the same run (`peak_fma`, `bw_read`, `bw_triad`). Each kernel's arithmetic intensity is labelled as a model: compulsory traffic (each matrix once) as an upper bound on intensity, plus a stated reuse model for B. The report never calls a model number "measured". Measured DRAM traffic would need VTune (an elevated step), so it is not planned; stated as a limitation. |
| 3 | Fair timing boundaries and equivalent inputs across dense and sparse kernels. | Valid; checked against the code, mostly already true. Same input: dense A is `csr_to_dense` of the same seeded CSR, B is the same seeded matrix, C the same buffer. Same boundary: every multiply kernel writes all of C inside the timed call; input generation, pool start-up and scratch allocation are outside it. Two choices had to be stated: `gemm_simd` packs A and B inside the timed call (as a BLAS does, so it is part of its cost), and the CSR conversion is not in the SpMM time (it is timed on its own in E8, with its allocation). | Written into HYPOTHESES.md (rules) and the report's method section. |
| 4 | Include a 100% density case and refine measurements around any crossover. | Valid. The overview's grid stopped at 50%. | Density grid now ends at 100%. Refinement is pre-registered: after the coarse grid, a script finds the two bracketing densities for each crossover and adds 5 log-spaced points between them, run in the same sitting with the same seed. The rule is committed before any data. |
| 5 | Establish correctness tolerances and kernel tuning procedures before measurement. | Tolerance: already fixed, and implemented: every result is checked against an FP64 reference with the rigorous bound gamma(t) times the sum of absolute products (t products per entry), err/bound must be <= 1, and the runner checks every point before timing it and stops the sweep if one fails. Tuning: valid gap, the overview had no procedure. | Tuning stage first (E7): pre-registered candidate tiles (dense) and widths (SpMM) at fixed sizes, winner = lowest median, fixed for the rest of the sweep and recorded. |
| 6 | Estimate total sweep runtime and avoid unnecessary combinations. | Valid. | The runner gets a dry-run that prints the estimated time per experiment before anything runs. Cuts: the naive scalar kernels only at small sizes, the column-major kernels only in E7, 8 threads only in E2. Target under about an hour. |
| 7 | The AI-resilience checkpoint must be an actual observed failure, not a predetermined conclusion. | Valid. The overview named which designs would lose before any run. The PDF's A2 checkpoint is a measured case: "an apparently optimized implementation loses due to layout, memory bandwidth, sparsity structure, or conversion overhead". (In the first reply to this concern the AI said the checkpoint would come from the bug log, e.g. B1-1; that mixed up the checkpoint with the AI-use note and was wrong.) | Each candidate is a hypothesis with a falsifier in HYPOTHESES.md (column-major B with gathers vs row-major; the widest SpMM tile at small N; 8 threads with SMT vs 4; SpMM at high density and with its conversion). The report shows only the case(s) the data actually show, and says so if a candidate did not lose. AI bugs (B1-1, ...) stay in this log, separately. |
| 8 | "an hour is that really necessary, there has got be a more effecient way of doing it while maintaining the quality" | **Valid, and the AI was wrong:** "about an hour" was quoted before the sweep was costed. Costed point by point it was about 280 points x ~4.5 s = 21-25 min at 11 repetitions of >= 200 ms. | Cut by arithmetic: 7 repetitions of >= 100 ms (calls sized to 1.5x, so ~150 ms each; the timer resolves 100 ns and the busy logger's 15.6 ms tick is still < 11% of a repetition); thread counts 1 and 4 only, with 2 and 8 only in E2; structures only at the 2048 size and 4 threads; the naive kernel only up to n = 1024; 4096 only at 4 threads; crossover refinement only where a sign change is found. About 200 points x ~1.4 s + the few slow points: target about 10 minutes, printed by the runner's dry-run before it starts. Quality check kept: if the median of a point's 7 repetitions has a spread (max-min)/median above 10%, that point is rerun once automatically. |
| 9 | Every audit must check that the work "actually relates to what is being asked for", not only that it is correct. | Valid. | [REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md) quotes every A2 requirement and rubric item with its evidence and a judgement. |
| 10 | "for the report you had a section of implementation and correctness. where in the previous project the report md file was formatted like an actual report with the graphs and points following what the guidelines wanted" (raised after formatting all four projects) | Valid. The report opened with an implementation and correctness section and grouped the experiments under rubric headings instead of the PDF's required experiments. | REPORT sections now follow the PDF's required experiments in order: correctness and single-thread baselines (2), SIMD and threading speedup (3), break-even (4), working set (5), roofline (6), layout, tiling and conversion (7), AI-resilience checkpoint (8). Each opens with the expected trend from HYPOTHESES.md. Kernel and test detail moved to [IMPLEMENTATION.md](IMPLEMENTATION.md). Section 2 adds a single-thread baseline table whose values come from `e2_speedup.csv`; no measured number changed. |
| 11 | "does it follow similar formatting in terms of submission to the other repo" (asked after the first formatting pass) | **The AI answered yes, and was wrong.** The README, AI-USE and RESULTS_TABLES matched the template, but the report body still opened with implementation, correctness and process sections instead of reading like the template's reports. Hector pointed this out the next day. | The reports were restructured under concern 10. |
| 12 | "do the same for the ai use md file cause i made more review and validation than that" | **Valid.** This note listed his overview concerns but left out most of his review and validation: the steps he ran and checked on the laptop, and the reviews and audits he ordered. | This section was rewritten to record all of it, and the development log moved to its own file, as in the template. |

Concerns 1-8 were raised on the overview, before any code was run, and
each changed the plan: the scalar baseline check with a negative control
(1), models labelled as models in the roofline (2), the 100% density
case and pre-registered refinement around d\* (4), tuning before
measuring (5), a costed sweep of about 10 minutes (6, 8), and an
AI-resilience case taken only from what the data show (7).

### Steps the student ran and checked on the laptop

Hector did not need to run any A2 step himself. The sweep ran through a
remote session while he kept the laptop plugged in and idle. His
validation of A2 was the overview review (concerns 1-8) and the reviews
below.

### Reviews and audits the student ordered

| Request (Hector's words) | What was done | What it found or changed |
| --- | --- | --- |
| A2 overview review: "My primary concern is measurement quality ... implementation and actual results remain unverified" (concerns 1-7), then "an hour is that really necessary" (concern 8) | Each adjustment was checked and built in before any code ran | Negative control for the scalar build, models labelled as models, 100% density case, pre-registered refinement, tuning before measuring, and a sweep of about 10 minutes instead of an hour |
| "do analysis on the hypotheses and the testing done whether anything was missed or any bugs or errors in analysis" | Closing audit. A separate script recomputed the G2-1 replacement, every roof, the speedups, every d* with its bracket, and the run-level checks from raw data. | 3 findings (A-1 to A-3), all corrected. No verdict changed. A-4 was found later, during A4's testing. |
| "analyze if the work being done actually relates to what is being asked for" (concern 9) | Requirement-by-requirement audit ([REQUIREMENTS_AUDIT.md](REQUIREMENTS_AUDIT.md)) | The frequency/governor row was added (A-3). C's layout is not varied, which is marked partial. |
| "those final partial items, could they be taken care of or are they unimportant" | Judged item by item | C's layout was left as it is: the PDF says "where helpful", and every kernel writes C one row at a time. The audit states this. |
| "do another passover over everything while checking what you deem to be important to review" | Every decimal in the report traced to `data/processed/` again | No change was needed. |
| "review all the scripts and test and ensure it relates to the project/guidelines ... no errors" | Every script and test mapped to the PDF; C compiled with `-fanalyzer`; Python and shell linted | F-1: six unchecked bookkeeping `malloc` calls and an unused import, both fixed. No measured number changed. |
| Format like his earlier repo (D3), then the report restructure (concern 10) | Reformatted, then restructured by the PDF's required experiments | REPORT sections 2-8. The implementation detail moved to IMPLEMENTATION.md. |

## Caught by the AI's own testing and review

Each row is detailed in [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md).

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
in the number-by-number check ([DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md), Batch 3).

## AI errors caught and retracted

| # | Claim | What the evidence showed | Correction |
| --- | --- | --- | --- |
| W1 | The full sweep needs "about an hour" (overview) | Costed point by point it was 21-25 minutes at the planned settings | Concern 8: the sweep was cut by arithmetic to about 10 minutes, keeping the spread rule |
| W2 | The AI-resilience checkpoint would come from the bug log (first reply to concern 7) | That mixed up the PDF's measured checkpoint with the AI-use note | Checkpoint taken only from cases the data show (REPORT 8.1) |
| W3 | Roofline points above the DRAM roof could be drawn as ordinary points (P-1) | It reads as kernels beating their roof | Cache roofs and hollow points |
| W4 | "Yes, it follows your earlier submission's layout" (answer to concern 11) | The report body still opened with implementation and correctness (concern 10) | Reports restructured |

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

## Development log

The chronological record of the work, batch by batch with every check, is
in [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md).
